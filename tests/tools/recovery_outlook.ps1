# Run once per pass in a freshly started, accountless classic Outlook test profile.
# The caller owns the process and waits for its exit before reopening the same copy.
param([Parameter(Mandatory=$true)][string]$Copy,[ValidateRange(2,3)][int]$Count=3,
      [Parameter(Mandatory=$true)][int]$OwnedProcess,[Parameter(Mandatory=$true)][string]$Profile,
      [switch]$KeepTestSession)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\outlook_test_session.ps1"
$running=@(Get-Process OUTLOOK -ErrorAction SilentlyContinue)
if($running.Count -ne 1 -or $running[0].Id -ne $OwnedProcess -or $Profile -notmatch '^OpenMailStudio-accept-[0-9a-f]{8}$'){
    throw 'Expected a dedicated test process and profile.'
}
$path=(Resolve-Path -LiteralPath $Copy).Path
if([IO.Path]::GetFileName($path) -notmatch '^outlook-copy-(broken|bad-item|teams|dense|converted)\.pst$'){throw 'Expected a synthetic output copy.'}
$step='activate classic Outlook'
Write-Output ("Pre-open SHA-256: "+(Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash)
$app=New-Object -ComObject Outlook.Application
$ns=$app.GetNamespace('MAPI')
if($ns.CurrentProfileName -ne $Profile){throw 'Test profile is not active.'}
if($ns.Accounts.Count -ne 0){throw 'Test profile has accounts'}
try{
    Write-Output ('Classic Outlook '+$running[0].FileVersion+' started in the test profile')
    Write-Output 'Opening synthetic copy'
    $step='mount PST'
    if(!($ns.Stores | Where-Object {$_.FilePath -eq $path})){$ns.AddStoreEx($path,2)}
    $store=$null
    foreach($candidate in $ns.Stores){if($candidate.FilePath -eq $path){$store=$candidate;break}}
    if(!$store){throw 'Test store not mounted'}
    $root=$store.GetRootFolder()
    Write-Output 'Test store mounted'
    $step='open synthetic folder'
    if([IO.Path]::GetFileName($path) -eq 'outlook-copy-dense.pst'){
        [long]$total=0
        $groups=0
        foreach($folder in $root.Folders){
            if($folder.Name -notmatch '^Scale archive ([0-9]+)$'){continue}
            $i=[int]$Matches[1]
            $expected=[Math]::Min(256,200000-256*($i-1))
            if($expected -le 0 -or $folder.Items.Count -ne $expected){throw ('Wrong folder population: '+$i)}
            $total+=$folder.Items.Count
            $groups++
            if($i -in @(1,391,782)){
                $samples=@((256*($i-1)+1),(256*($i-1)+$expected))
                Test-ArchiveFolderSearch 'dense' $folder @(foreach($serial in $samples){"Scale message $serial"})
                foreach($serial in $samples){
                    $item=$folder.Items.Find("[Subject] = 'Scale message $serial'")
                    if(!$item -or $item.Body.TrimEnd() -ne "Synthetic recovery test message $serial" -or $item.Attachments.Count -ne 0){throw ('Dense item differs: '+$serial)}
                }
            }
        }
        if($groups -ne 782 -or $total -ne 200000){throw 'Dense mailbox counts differ'}
        Write-Output 'Verified 782 folder populations, 200000 items, six sampled bodies and empty attachments.'
        return
    }
    if([IO.Path]::GetFileName($path) -eq 'outlook-copy-teams.pst'){
        $teamA=$root.Folders.Item('Team A')
        $teamB=$root.Folders.Item('Team B')
        $empty=$teamA.Folders.Item('Empty')
        if($empty.Items.Count -ne 0 -or $teamA.Items.Count -ne 0 -or $teamB.Items.Count -ne 0){throw 'Empty folders changed'}
        foreach($team in @('Team A','Team B')){
            $contracts=$root.Folders.Item($team).Folders.Item('Contracts')
            $subjects=@(foreach($item in $contracts.Items){$item.Subject})
            $expected=if($team -eq 'Team A'){'Recovery sample A|Recovery sample B|Recovery sample C'}else{'Recovery sample C'}
            if((($subjects|Sort-Object) -join '|') -ne $expected){throw ('Wrong messages under '+$team)}
            Test-ArchiveFolderSearch $team $contracts $subjects
        }
        Write-Output 'Verified both original Contracts folder paths, all four subjects, and empty Team A/Empty.'
        return
    }
    $parent=$root
    if([IO.Path]::GetFileName($path) -eq 'outlook-copy-converted.pst'){
        $parent=$root.Folders.Item('Imported OST').Folders.Item('Top of Personal Folders')
    }
    $folder=$parent.Folders.Item('M7 synthetic corpus')
    if($folder.Items.Count -ne $Count){throw 'Unexpected message count'}
    $subjects=@()
    foreach($entry in $folder.Items){
        $step='open synthetic item'
        Write-Output ('Opening item '+($subjects.Count+1))
        $msg=$ns.GetItemFromID($entry.EntryID,$store.StoreID)
        $subjects+=$msg.Subject
        $step='read sender'
        Write-Output ("Reading item "+$subjects.Count)
        if($msg.SenderName -ne 'Synthetic sender'){throw 'Sender differs'}
        $step='read plain text body'
        if($msg.Body.TrimEnd() -ne ('A'*12000)){throw 'Body differs'}
        $step='read attachment metadata'
        $attachments=$msg.Attachments
        if($attachments.Count -ne 1){throw ("Expected one attachment; Outlook listed "+$attachments.Count)}
        $attachment=$attachments.Item(1)
        if($attachment.FileName -ne 'synthetic.bin'){throw ("Synthetic attachment name differs: "+$attachment.FileName)}
        $step='read delivery time'
        $stamp=$msg.PropertyAccessor.GetProperty('http://schemas.microsoft.com/mapi/proptag/0x0E060040')
        if($stamp.ToString('yyyy-MM-dd HH:mm:ss') -ne [datetime]::FromFileTimeUtc(133000000000000000).ToString('yyyy-MM-dd HH:mm:ss')){throw 'Delivery date differs'}
        $leaf=Join-Path ([IO.Path]::GetDirectoryName($path)) ([guid]::NewGuid().ToString()+'.bin')
        $step='compare attachment bytes'
        try{
            $msg.Attachments.Item(1).SaveAsFile($leaf)
            $raw=[IO.File]::ReadAllBytes($leaf)
            if($raw.Length -ne 12000 -or ($raw | Where-Object {$_ -ne 90} | Select-Object -First 1)){throw 'Attachment bytes differ'}
        }finally{if([IO.File]::Exists($leaf)){[IO.File]::Delete($leaf)}}
    }
    $expected=if($Count -eq 3){'Recovery sample A|Recovery sample B|Recovery sample C'}else{'Recovery sample B|Recovery sample C'}
    if((($subjects|Sort-Object) -join '|') -ne $expected){throw 'Subjects differ'}
    if([IO.Path]::GetFileName($path) -in 'outlook-copy-broken.pst','outlook-copy-bad-item.pst'){
        Test-ArchiveFolderSearch 'recovery' $folder $subjects
    }
    Write-Output ("Classic Outlook "+$app.Version+": mounted and read "+$Count+" synthetic messages and attachments")
}catch{
    Write-Output ("Classic Outlook failed at: "+$step)
    throw
}finally{
    if(Get-Process -Id $OwnedProcess -ErrorAction SilentlyContinue){
        try{if($root){$ns.RemoveStore($root)}}finally{if(!$KeepTestSession){$app.Quit()}}
    }
}
