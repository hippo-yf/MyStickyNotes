$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot
. "$project/bin/note-records.ps1"
function Assert($condition,$message){if(!$condition){throw $message}}
function Hex($text){[BitConverter]::ToString([Text.Encoding]::ASCII.GetBytes("{\rtf1\ansi $text}")).Replace('-','').ToLowerInvariant()}
function Clone($value){$value|ConvertTo-Json -Depth 32|ConvertFrom-Json}
function Write-Note($path,$note){[IO.File]::WriteAllText($path,($note|ConvertTo-Json -Depth 32),[Text.UTF8Encoding]::new($false))}
function Read-Note($path){Get-Content $path -Raw -Encoding UTF8|ConvertFrom-Json}
function Git-Test {& git @args|Out-Null;if($LASTEXITCODE){throw "git failed: $args"}}
function Record($text,$source,$order){
    [pscustomobject]@{source=[pscustomobject]@{deviceId=$source;deviceName=$source};modifiedBy=[pscustomobject]@{deviceId=$source;deviceName=$source};
        modifiedAt='2026-11-30T08:00:00.000Z';kind='paragraph';order=$order;deleted=$false;clock=[pscustomobject]@{$source=1};rtf=(Hex $text)}
}
function Change($note,$author,$text,$deleted=$false){
    $ticks=[double]$note.clock.$author+1
    $note.clock|Add-Member -NotePropertyName $author -NotePropertyValue $ticks -Force
    $note.modifiedBy=[pscustomobject]@{deviceId=$author;deviceName=$author}
    $note.modifiedAt='2026-11-30T08:01:00.000Z';$note.rtf=Hex $text;$note|Add-Member -NotePropertyName deleted -NotePropertyValue $deleted -Force
}
$template=Read-Note "$project/.build/notes-native-test/notes.json"
$template.sshKeyPath='key';$template.knownHostsPath='hosts';$template.giteeRepository='test/note-records'
$template.removedNotes=[pscustomobject]@{}
$template.appVersion='0.0.0'
$template.notes=[pscustomobject]@{one=(Record 'First' 'A' 1024);two=(Record 'Second' 'B' 2048)}
$local=Clone $template;$remote=Clone $template
Change $local.notes.one 'B' 'First edited by B';Change $remote.notes.two 'A' 'Second edited by A'
$joined=Merge-Notes $local $remote
Assert ($joined.notes.one.source.deviceId -eq 'A' -and $joined.notes.one.modifiedBy.deviceId -eq 'B') 'cross-device edit preserves original source'
Assert ($joined.notes.two.modifiedBy.deviceId -eq 'A') 'independent record changes both retained'
$local=Clone $template;$remote=Clone $template
Change $local.notes.one 'A' 'Concurrent A';Change $remote.notes.one 'B' 'Concurrent B'
$joined=Merge-Notes $local $remote;$reversed=Merge-Notes $remote $local
Assert (@($joined.notes.PSObject.Properties).Count -eq 3) 'same-record conflict keeps both versions'
Assert (($joined.notes|ConvertTo-Json -Depth 32 -Compress) -ceq ($reversed.notes|ConvertTo-Json -Depth 32 -Compress)) 'conflict merge converges regardless of direction'
$again=Merge-Notes $joined $remote
Assert (@($again.notes.PSObject.Properties).Count -eq 3) 'conflict retry does not duplicate'
Change $again.notes.two 'A' 'Second' $true
$deleted=Merge-Notes $template $again
Assert ($null -eq $deleted.notes.PSObject.Properties['two'] -and $null -ne $deleted.removedNotes.two) 'deleted content removed and deletion propagates'
Assert ($null -eq (Merge-Notes $deleted $template).notes.PSObject.Properties['two']) 'stale record does not resurrect'
$concurrent=Clone $template;Change $concurrent.notes.two 'B' 'Concurrent edit of removed content'
$concurrentResult=Merge-Notes $deleted $concurrent
Assert ($null -eq $concurrentResult.notes.PSObject.Properties['two']) 'deleted note does not return as conflict history'
Assert (@($concurrentResult.removedNotes.two.PSObject.Properties | Where-Object {$_.Value -isnot [ValueType]}).Count -eq 0) 'removal marker holds only version counters'

$run=Join-Path $project ('.build/note-sync-test-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($run)|Out-Null
$bare=Join-Path $run 'remote.git';$seed=Join-Path $run 'seed'
Git-Test init --bare --quiet $bare;Git-Test init --quiet $seed
# Exercise native migration of a real previous-format remote file.
$legacy=Clone $template;$legacy.'cache-fmt-version'=4;$legacy.PSObject.Properties.Remove('notes');$legacy|Add-Member richText (Hex 'Legacy remote')
Write-Note "$seed/notes.json" $legacy
Git-Test -C $seed add notes.json;Git-Test -C $seed -c user.name=Test -c user.email=test@localhost commit --quiet -m seed
Git-Test -C $seed remote add origin $bare;Git-Test -C $seed push --quiet origin HEAD:master
function Device($name,$document){
    $dir=Join-Path $run $name;[IO.Directory]::CreateDirectory($dir)|Out-Null
    Copy-Item "$project/bin/sync.ps1","$project/bin/note-records.ps1","$project/.build/StickyNotes.exe" $dir
    [IO.File]::WriteAllText("$dir/key",'fixture');[IO.File]::WriteAllText("$dir/hosts",'fixture')
    Write-Note "$dir/notes.json" $document;return $dir
}
function Sync($dir){& powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$dir/sync.ps1"|Out-Null;return $LASTEXITCODE}
$previous=@{};foreach($name in @('GIT_CONFIG_COUNT','GIT_CONFIG_KEY_0','GIT_CONFIG_VALUE_0')){$previous[$name]=[Environment]::GetEnvironmentVariable($name)}
try {
    $env:GIT_CONFIG_COUNT='1';$env:GIT_CONFIG_KEY_0="url.$($bare.Replace('\','/')).insteadOf";$env:GIT_CONFIG_VALUE_0='git@gitee.com:test/note-records.git'
    $a=Device 'a' $template;Assert ((Sync $a) -eq 10) 'first sync migrates and merges'
    $state=Read-Note "$a/notes.json";Assert (@($state.notes.PSObject.Properties).Count -eq 3) 'legacy remote retained'
    Assert ($state.appVersion -ceq [Diagnostics.FileVersionInfo]::GetVersionInfo("$a/StickyNotes.exe").ProductVersion) 'sync overwrites stale writer version'
    $b=Device 'b' $state
    $stateA=Clone $state;$stateB=Clone $state
    Change $stateA.notes.one 'B' 'Cross-device changed';Change $stateB.notes.two 'A' 'Independent change'
    Write-Note "$a/notes.json" $stateA;Write-Note "$b/notes.json" $stateB
    $rc=Sync $a;Assert ($rc -in @(0,10)) 'first device pushes'
    Assert ((Sync $b) -eq 10) 'second merges independent changes'
    Assert ((Sync $a) -eq 10) 'first receives second changes'
    $state=Read-Note "$a/notes.json";Assert ($state.notes.one.modifiedBy.deviceId -eq 'B' -and $state.notes.two.modifiedBy.deviceId -eq 'A') 'both author updates synchronized'
    Assert ((Sync $a) -eq 0) 'unchanged sync no local replacement'
    Change $state.notes.two 'A' 'Independent change' $true;Write-Note "$a/notes.json" $state
    [IO.File]::WriteAllText("$bare/hooks/pre-receive","#!/bin/sh`nexit 1`n",[Text.UTF8Encoding]::new($false))
    $before=(Get-FileHash "$a/notes.json").Hash;Assert ((Sync $a) -eq 1) 'push rejection reported'
    Assert ((Get-FileHash "$a/notes.json").Hash -eq $before) 'push failure preserves local data'
    Remove-Item -LiteralPath "$bare/hooks/pre-receive"
    $bState=Read-Note "$b/notes.json";Change $bState.notes.one 'B' 'Remote advanced';Write-Note "$b/notes.json" $bState
    $rc=Sync $b;Assert ($rc -in @(0,10)) 'remote advances while first upload pending'
    Assert ((Sync $a) -eq 10) 'diverged retry merges'
    $state=Read-Note "$a/notes.json";Assert ($null -eq $state.notes.PSObject.Properties['two'] -and $null -ne $state.removedNotes.two) 'deletion retained after retry without content'
    Assert ($state.notes.one.rtf -eq (Hex 'Remote advanced')) 'other note latest content retained'
    Write-Output 'PASS: provenance, independent edits, deterministic conflict copies, deletion, legacy migration, two-device Git sync, failed push and diverged retry'
} finally {foreach($name in $previous.Keys){[Environment]::SetEnvironmentVariable($name,$previous[$name])}}
