function Format-NoteDocument($document) {
    # Pin the two version fields at the beginning, regardless of input order.
    $properties=@($document.PSObject.Properties['appVersion'], $document.PSObject.Properties['cache-fmt-version'])
    $properties+=@($document.PSObject.Properties|Where-Object {$_.Name -cnotin @('appVersion','cache-fmt-version')})
    $fields=@(foreach($property in $properties){
        if($null -eq $property){throw 'Missing version field'}
        $key=ConvertTo-Json -InputObject $property.Name -Compress
        if($property.Name -cin @('notes','removedNotes')){
            $entries=@(foreach($entry in $property.Value.PSObject.Properties){
                '    '+(ConvertTo-Json -InputObject $entry.Name -Compress)+': '+(ConvertTo-Json -InputObject $entry.Value -Depth 32 -Compress)
            })
            $value=if($entries.Count){"{`n"+($entries -join ",`n")+"`n  }"}else{'{}'}
        }else{
            $value=(ConvertTo-Json -InputObject $property.Value -Depth 32) -replace '\r?\n',"`n  "
        }
        '  '+$key+': '+$value
    })
    return "{`n"+($fields -join ",`n")+"`n}`n"
}

function Assert-NoteClock($clock){
    if($clock -isnot [pscustomobject] -or !@($clock.PSObject.Properties).Count){throw 'Empty note clock'}
    foreach($tick in $clock.PSObject.Properties){
        if(!$tick.Name -or $tick.Value -isnot [ValueType] -or $tick.Value -lt 1 -or $tick.Value -gt 9007199254740990 -or $tick.Value % 1 -ne 0){throw 'Invalid note clock'}
    }
}
function Read-NoteRecords($document) {
    if($document.'cache-fmt-version' -notin @(6,7) -or $document.notes -isnot [pscustomobject]){throw 'Expected notes format 6 or 7'}
    $records=[ordered]@{}
    foreach($entry in $document.notes.PSObject.Properties){
        $note=$entry.Value
        Assert-NoteClock $note.clock
        if(!$entry.Name){throw 'Empty note ID'}
        if($note.deleted -eq $true){$records[$entry.Name]=[pscustomobject]@{deleted=$true;clock=$note.clock};continue}
        if($null -eq $note.PSObject.Properties['deleted']){$note|Add-Member -NotePropertyName deleted -NotePropertyValue $false}
        if(!$entry.Name -or $note.kind -notin @('paragraph','unordered-list-item','ordered-list') -or
           $note.source.deviceId -isnot [string] -or !$note.source.deviceId -or $note.source.deviceName -isnot [string] -or
           $note.modifiedBy.deviceId -isnot [string] -or !$note.modifiedBy.deviceId -or $note.modifiedBy.deviceName -isnot [string] -or
           $note.modifiedAt -isnot [string] -or ($note.modifiedAt -and $note.modifiedAt -notmatch '^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z$') -or
           $note.order -isnot [ValueType] -or $note.order -le 0 -or [double]::IsInfinity($note.order) -or [double]::IsNaN($note.order) -or
           $note.deleted -isnot [bool] -or $note.clock -isnot [pscustomobject] -or
           $note.rtf -isnot [string] -or $note.rtf -notmatch '^(?i)7b5c727466(?:[0-9a-f]{2})+$') {throw "Invalid note: $($entry.Name)"}
        $records[$entry.Name]=$note
    }
    if($null -ne $document.PSObject.Properties['removedNotes']){
        if($document.removedNotes -isnot [pscustomobject]){throw 'Invalid removedNotes'}
        foreach($entry in $document.removedNotes.PSObject.Properties){
            if(!$entry.Name){throw 'Empty removed note ID'}
            Assert-NoteClock $entry.Value
            $clock=$entry.Value
            if($records.Contains($entry.Name)){$clock=Join-NoteClock $clock $records[$entry.Name].clock}
            $records[$entry.Name]=[pscustomobject]@{deleted=$true;clock=$clock}
        }
    }
    return ,$records
}
function Note-Payload($note){
    # Fixed field order and normalized RTF make the tie break independent of JSON formatting.
    [ordered]@{source=$note.source.deviceId;sourceName=$note.source.deviceName;author=$note.modifiedBy.deviceId;authorName=$note.modifiedBy.deviceName;
        modifiedAt=$note.modifiedAt;kind=$note.kind;order=$note.order;deleted=$note.deleted;rtf=$note.rtf.ToLowerInvariant();conflictOf=[string]$note.conflictOf} | ConvertTo-Json -Compress
}
function Note-Hash($text){
    $sha=[Security.Cryptography.SHA256]::Create()
    try{[BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($text))).Replace('-','').ToLowerInvariant()}finally{$sha.Dispose()}
}
function Join-NoteClock($a,$b){
    $joined=[ordered]@{}
    foreach($id in @(@($a.PSObject.Properties.Name)+@($b.PSObject.Properties.Name)|Sort-Object -Unique)){
        $joined[$id]=[Math]::Max([double]$a.$id,[double]$b.$id)
    }
    [pscustomobject]$joined
}
function Merge-Notes($localDocument,$remoteDocument){
    $merged=$localDocument|ConvertTo-Json -Depth 32|ConvertFrom-Json
    $records=Read-NoteRecords $merged
    $queue=[Collections.Queue]::new()
    if($null -ne $remoteDocument){
        $remote=Read-NoteRecords ($remoteDocument|ConvertTo-Json -Depth 32|ConvertFrom-Json)
        foreach($id in $remote.Keys){$queue.Enqueue(@($id,$remote[$id]))}
    }
    while($queue.Count){
        $item=$queue.Dequeue();$id=$item[0];$incoming=$item[1]
        if(!$records.Contains($id)){$records[$id]=$incoming;continue}
        $local=$records[$id];$greater=$false;$less=$false
        $clock=Join-NoteClock $local.clock $incoming.clock
        # Removal is permanent for this ID, including against concurrent edits.
        # Keep only the causal marker, never the deleted content or metadata.
        if($local.deleted -or $incoming.deleted){
            $records[$id]=[pscustomobject]@{deleted=$true;clock=$clock};continue
        }
        foreach($tick in $clock.PSObject.Properties){
            $a=[double]$local.clock.($tick.Name);$b=[double]$incoming.clock.($tick.Name)
            if($a -gt $b){$greater=$true};if($a -lt $b){$less=$true}
        }
        if($less -and !$greater){$records[$id]=$incoming;continue}
        if($greater -and !$less){continue}
        $aPayload=Note-Payload $local;$bPayload=Note-Payload $incoming
        if($aPayload -ceq $bPayload){$local.clock=$clock;continue}
        # Concurrent edits: keep a deterministic winner at the original ID and
        # retain the other version as a separately editable conflict note.
        $aKey=$local.modifiedAt+'|'+$local.modifiedBy.deviceId+'|'+(Note-Hash $aPayload)
        $bKey=$incoming.modifiedAt+'|'+$incoming.modifiedBy.deviceId+'|'+(Note-Hash $bPayload)
        if([string]::CompareOrdinal($aKey,$bKey) -ge 0){$winner=$local;$loser=$incoming;$payload=$bPayload}
        else{$winner=$incoming;$loser=$local;$payload=$aPayload}
        $copy=$loser|ConvertTo-Json -Depth 32|ConvertFrom-Json
        $copy|Add-Member -NotePropertyName conflictOf -NotePropertyValue $id -Force
        $copyId=$id+'~'+(Note-Hash $payload)
        $winner=$winner|ConvertTo-Json -Depth 32|ConvertFrom-Json
        $winner.clock=$clock;$records[$id]=$winner
        $queue.Enqueue(@($copyId,$copy))
    }
    $sorted=[ordered]@{};$removed=[ordered]@{}
    foreach($id in @($records.Keys|Sort-Object)){
        $note=$records[$id];$note.clock=Join-NoteClock $note.clock $note.clock
        if($note.deleted){$removed[$id]=$note.clock}
        else{$note.PSObject.Properties.Remove('deleted');$sorted[$id]=$note}
    }
    $merged.notes=[pscustomobject]$sorted
    $merged|Add-Member -NotePropertyName removedNotes -NotePropertyValue ([pscustomobject]$removed) -Force
    $merged.'cache-fmt-version'=7
    return $merged
}
