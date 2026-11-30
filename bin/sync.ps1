$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$repo=Join-Path $root '.sync-repo'
$repoArgs=@()
. (Join-Path $root 'note-records.ps1')
function gitok {
    $ErrorActionPreference='Continue'
    $output=& git @repoArgs @args 2>&1
    $code=$LASTEXITCODE
    $lines=@($output | ForEach-Object { "$_" -replace '\x1b\[[0-9;]*m','' })
    foreach($line in $lines){
        if($line -match '^\s*(remote:\s*)?(warning|警告)\s*[:：]'){
            Add-Content "$root/sync.log" ("[{0:yyyy-MM-dd HH:mm:ss}] WARN {1}" -f (Get-Date),$line.Trim())
        }
    }
    if($code){
        $detail=($output | Where-Object { $_ -is [System.Management.Automation.ErrorRecord] } | ForEach-Object { "$_" -replace '\x1b\[[0-9;]*m','' }) -join ' | '
        throw "git $($args[0]) failed ($code) $detail"
    }
    $lines
} 
function hashfile($p){if(Test-Path $p){(Get-FileHash $p).Hash}else{''}}
try {
$log=Get-Item "$root/sync.log" -ErrorAction SilentlyContinue
if($log -and $log.Length -gt 1MB){[IO.File]::Copy($log.FullName,"$root/sync.previous.log",$true);[IO.File]::WriteAllText($log.FullName,"")}
$config=if(Test-Path "$root/notes.json"){Get-Content "$root/notes.json" -Raw -Encoding UTF8 | ConvertFrom-Json}
function setting($name,$default){
    if($null -eq $config -or $null -eq $config.PSObject.Properties[$name]){return $default}
    $value=$config.$name
    if($value -isnot [string] -or [string]::IsNullOrWhiteSpace($value)){throw "Invalid setting: $name"}
    return $value
}
function sshPath($path){
    if(![IO.Path]::IsPathRooted($path)){$path=Join-Path $root $path}
    return (Get-Item -LiteralPath $path -ErrorAction Stop).FullName.Replace('\','/')
}
$env:NOTE_SYNC_KEY=sshPath (setting 'sshKeyPath' 'ssh/id_ed25519')
$hostsPath=$config.knownHostsPath
if($null -eq $config -or $null -eq $config.PSObject.Properties['knownHostsPath']){
    $hostsPath='ssh/gitee_known_hosts'
}elseif($hostsPath -is [string] -and $hostsPath.Length -eq 0){
    $hostsPath=Join-Path $HOME '.ssh/known_hosts'
}elseif($hostsPath -isnot [string] -or [string]::IsNullOrWhiteSpace($hostsPath)){
    throw 'Invalid setting: knownHostsPath'
}
$env:NOTE_SYNC_HOSTS=sshPath $hostsPath
$env:GIT_TERMINAL_PROMPT='0'
$env:GIT_SSH_COMMAND='ssh -o ConnectTimeout=12 -o ServerAliveInterval=10 -o ServerAliveCountMax=2 -o BatchMode=yes -o IdentitiesOnly=yes -o StrictHostKeyChecking=yes -o "UserKnownHostsFile=\"$NOTE_SYNC_HOSTS\"" -i "$NOTE_SYNC_KEY"'
$slug=setting 'giteeRepository' 'hippo-yf/my-sticky-notes-cache'
if($slug -notmatch '^[a-zA-Z0-9_-][a-zA-Z0-9._-]*/[a-zA-Z0-9_-][a-zA-Z0-9._-]*$'){throw 'Invalid giteeRepository: expected owner/repository'}
$url="git@gitee.com:$slug.git"
$state="$root/.last-sync"
if($slug -cne 'hippo-yf/my-sticky-notes-cache'){
    $sha=[Security.Cryptography.SHA256]::Create()
    try{$id=[BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($slug))).Replace('-','').Substring(0,20)}finally{$sha.Dispose()}
    $repo="$root/.sync-repo-$id"
    $state="$root/.last-sync-$id"
}
if(!(Test-Path "$repo/.git")){
    gitok clone --quiet $url $repo
}
Set-Location -LiteralPath $repo
$gitPath=(Get-Item -LiteralPath $repo).FullName.Replace('\','/')
$repoArgs=@('-c',"safe.directory=$gitPath",'-c','core.autocrlf=false','-C',$repo,"--git-dir=$repo/.git","--work-tree=$repo")
if((gitok rev-parse --is-inside-work-tree) -ne 'true'){throw "Invalid sync working tree: $repo"}
$refs=gitok ls-remote --symref origin HEAD
$branch=$null
foreach($ref in $refs){
    if("$ref" -match '^ref: refs/heads/(.+)\s+HEAD$'){ $branch=$Matches[1];break }
}
if($branch){
    # Recover a rejected push without discarding its local commit or the editable note.
    try { gitok pull --ff-only origin $branch }
    catch {
        $pullError=$_

        $head=gitok rev-parse HEAD
        gitok fetch origin $branch
        $remoteHead=gitok rev-parse FETCH_HEAD
        & git @repoArgs merge-base --is-ancestor $head $remoteHead
        if($LASTEXITCODE -ne 1){throw $pullError}
        & git @repoArgs merge-base --is-ancestor $remoteHead $head
        if($LASTEXITCODE -ne 1){throw $pullError}
        if(gitok status --porcelain){throw $pullError}
        gitok branch "saved-sync-$([guid]::NewGuid().ToString('N'))" $head
        gitok checkout --quiet --detach $remoteHead
    }
}else{
    $branch=(gitok symbolic-ref --short HEAD).Trim()
} 
$local="$root/notes.json"
if((gitok config --get remote.origin.url) -cne $url){throw 'Sync cache origin does not match giteeRepository'}
$downloaded=$false
if($null -eq $config){throw 'Open the app and save a local note before syncing.'}
if($config.'cache-fmt-version' -ne 7){throw 'Restart the updated app to migrate this note before syncing.'}
$remoteNote=if(Test-Path 'notes.json'){Get-Content 'notes.json' -Raw -Encoding UTF8 | ConvertFrom-Json}else{$null}
if($null -ne $remoteNote){Copy-Item notes.json "$root/notes.remote.json" -Force}
if($null -ne $remoteNote -and $remoteNote.'cache-fmt-version' -ne 7){
    $migration=Join-Path $root '.sync-migration'
    [IO.Directory]::CreateDirectory($migration)|Out-Null
    Copy-Item notes.json (Join-Path $migration 'notes.json') -Force
    $upgrade=New-Object Diagnostics.ProcessStartInfo
    $upgrade.FileName=Join-Path $root 'StickyNotes.exe'
    $upgrade.Arguments='--upgrade-note';$upgrade.WorkingDirectory=$migration
    $upgrade.UseShellExecute=$false;$upgrade.CreateNoWindow=$true
    $process=[Diagnostics.Process]::Start($upgrade)
    try{
        if(!$process.WaitForExit(60000)){$process.Kill();throw 'Legacy migration timed out'}
        if($process.ExitCode -ne 0){throw 'Legacy remote migration failed. Originals preserved.'}
    }finally{$process.Dispose()}
    $remoteNote=Get-Content (Join-Path $migration 'notes.json') -Raw -Encoding UTF8|ConvertFrom-Json
}
$merged=Merge-Notes $config $remoteNote
$currentVersion=[Diagnostics.FileVersionInfo]::GetVersionInfo((Join-Path $root 'StickyNotes.exe')).ProductVersion
if([string]::IsNullOrWhiteSpace($currentVersion)){throw 'Cannot determine application version'}
$merged|Add-Member -NotePropertyName appVersion -NotePropertyValue $currentVersion -Force
$merged|Add-Member -NotePropertyName cache-fmt-version -NotePropertyValue 7 -Force
$candidate=Join-Path $root '.sync-candidate'
[IO.Directory]::CreateDirectory($candidate) | Out-Null
$candidateFile=Join-Path $candidate 'notes.json'
[IO.File]::WriteAllText($candidateFile,(Format-NoteDocument $merged),[Text.UTF8Encoding]::new($false))
$start=New-Object Diagnostics.ProcessStartInfo
$start.FileName=Join-Path $root 'StickyNotes.exe'
$start.Arguments='--validate-note'
$start.WorkingDirectory=$candidate
$start.UseShellExecute=$false
$start.CreateNoWindow=$true
$validator=[Diagnostics.Process]::Start($start)
try{
    if(!$validator.WaitForExit(60000)){$validator.Kill();throw 'Merged note validation timed out'}
    if($validator.ExitCode -ne 0){throw 'Merged note failed application validation. Originals preserved.'}
}finally{$validator.Dispose()}
if((hashfile $candidateFile) -ne (hashfile 'notes.json')){
    Copy-Item $candidateFile notes.json -Force
    gitok add -- notes.json
    gitok -c user.name=StickyNotes -c user.email=notes@localhost commit --quiet -m 'Merge note records'
}
$head=gitok rev-parse HEAD
if(!($refs -match "^$head\s+HEAD$")){gitok push --quiet origin "HEAD:refs/heads/$branch"}
# Do not replace the editor's file until the push has succeeded. A failed push
# leaves local notes untouched, and the next attempt merges fresh remote records.
if((hashfile $local) -ne (hashfile $candidateFile)){
    Copy-Item $candidateFile "$local.incoming" -Force
    [IO.File]::Replace("$local.incoming",$local,"$local.bak")
    $downloaded=$true
}
Set-Content "$state.tmp" (hashfile $local)
if(Test-Path $state){[IO.File]::Replace("$state.tmp",$state,"$state.bak")}
else{[IO.File]::Move("$state.tmp",$state)}
if($downloaded){exit 10}
exit 0 
}catch{Add-Content "$root/sync.log" ("[{0:yyyy-MM-dd HH:mm:ss}] ERROR {1}" -f (Get-Date),$_.Exception.Message);exit 1}
