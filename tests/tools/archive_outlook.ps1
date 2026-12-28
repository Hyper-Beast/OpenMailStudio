# Windows PowerShell 5, classic Outlook closed. Use archive_worker_test --keep
# or a dedicated disposable local QA directory with -CountOnly.
param([Parameter(Mandatory=$true)][string]$Corpus,[string]$Session,[int]$Owned,
      [ValidatePattern('^OpenMailStudio-accept-[0-9a-f]{8}$')][string]$ReuseTestProfile,
      [switch]$CountOnly,[switch]$Mcp,[switch]$PstOnly)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\outlook_test_session.ps1"
$base=(Resolve-Path -LiteralPath $Corpus).Path
$exe=(Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\OUTLOOK.EXE').'(default)'
$key='HKCU:\Software\Microsoft\Office\16.0\Outlook'
$default=(Get-ItemPropertyValue -LiteralPath $key -Name DefaultProfile)
$expected=[ordered]@{'selected'='B';'year-1'='A';'year-2'='B';'year-3'='C';'folder'='ABC';'merged'='AABBC';'combined'='AABC'}
$expected['size']='ABC'
if($PstOnly){
    if($CountOnly -or $Mcp){throw 'Use -PstOnly with the synthetic split and merge corpus only'}
    $expected.Remove('selected')
}
$names=@{}
if(Test-Path -LiteralPath (Join-Path $base 'year-undated.pst')){
    $names=@{'year-1'='year-2023';'year-2'='year-2024';'year-3'='year-undated'
        'month-1'='month-2023-12';'month-2'='month-2024-02';'month-3'='month-undated'
        'range-1'='range-before-2024-01-01';'range-2'='range-2024-01-01_to_2024-02-29'
        'range-3'='range-undated';'folder'='folder-M7 synthetic corpus'
        'by-folder-1'='by-folder-Team A-Contracts';'by-folder-2'='by-folder-Team B-Contracts'}
}
function Get-ArchiveOriginal($name){
    if($names.ContainsKey($name)){$name=$names[$name]}
    Join-Path $base ($name+'.pst')
}
foreach($kind in 'month','range'){
    $expected["$kind-1"]='A'
    $expected["$kind-2"]='B'
    $expected["$kind-3"]='C'
}
if(Test-Path -LiteralPath (Join-Path $base 'month-2024-01.pst')){
    $names['month-1']='month-2024-01'
    foreach($kind in 'year','range'){
        $expected.Remove("$kind-1")
        $expected["$kind-2"]='AB'
    }
}
if(Test-Path -LiteralPath (Join-Path $base 'typed.pst')){
    foreach($name in 'by-folder-1','by-folder-2','partial','typed'){
        $expected[$name]='extended'
    }
    foreach($n in 1..6){$expected["limit-$n"]='extended'}
}
if(Test-Path -LiteralPath (Join-Path $base 'embedded-copy-M7 synthetic corpus.pst')){
    $expected['embedded-copy-M7 synthetic corpus']='embedded'
    $expected['hidden-Scale archive 1']='associated'
    $expected['with-hidden']='associated'
}
if($CountOnly){
    $expected=[ordered]@{}
    $names=@{}
    foreach($file in Get-ChildItem -LiteralPath $base -Filter '*.pst' -File){
        if($file.BaseName -notmatch '^(everything|years-[0-9]{4}|years-undated|merged|dated|sample|body|narrow|topic|out)$'){continue}
        $report=Get-Content -LiteralPath ($file.FullName+'.report.json') -Raw -Encoding UTF8 | ConvertFrom-Json
        if($report.status -ne 'complete' -or !$report.converted_normal){throw 'Incomplete QA volume'}
        $expected[$file.BaseName]=[int]$report.converted_normal
    }
    if(!$expected.Count){throw 'No QA volumes'}
}
if($Mcp){
    $names=@{}
    $expected=[ordered]@{'whole'='ABC';'select'='B';'merge'='ABBC';'repair'='ABC';'split-2024-01'='A';'split-2024-02'='B';'split-undated'='C'}
}
function Test-McpVolume($root,$name,$dir){
    $stack=New-Object System.Collections.Stack
    $stack.Push($root)
    $letters=@()
    while($stack.Count){
        $folder=$stack.Pop()
        for($i=1;$i -le $folder.Folders.Count;$i++){$stack.Push($folder.Folders.Item($i))}
        for($i=1;$i -le $folder.Items.Count;$i++){
            $entry=$folder.Items.Item($i)
            $msg=$ns.GetItemFromID($entry.EntryID,$store.StoreID)
            if($msg.Subject -notmatch '^Recovery sample ([ABC])$'){throw 'Unexpected synthetic subject'}
            $letters+=$Matches[1]
            if($msg.SenderName -ne 'Synthetic sender' -or $msg.Body.TrimEnd() -ne ('A'*12000)){throw 'Sender or body mismatch'}
            if($msg.Recipients.Count -ne 1 -or $msg.Recipients.Item(1).Name -ne 'Example'){throw 'Recipient mismatch'}
            if($msg.Attachments.Count -ne 1 -or $msg.Attachments.Item(1).FileName -ne 'synthetic.bin'){throw 'Metadata mismatch'}
            $leaf=Join-Path $dir.FullName ([guid]::NewGuid().ToString()+'.bin')
            try{
                $msg.Attachments.Item(1).SaveAsFile($leaf)
                $data=[IO.File]::ReadAllBytes($leaf)
                if([Text.Encoding]::ASCII.GetString($data) -cne ('Z'*12000)){throw 'Payload mismatch'}
            }finally{if([IO.File]::Exists($leaf)){[IO.File]::Delete($leaf)}}
        }
    }
    if((($letters|Sort-Object) -join '') -ne $expected[$name]){throw 'Population mismatch'}
    Write-Output "$name OK $($letters.Count)"
}
function Test-Counts($root,$target){
    $stack=New-Object System.Collections.Stack
    $stack.Push($root)
    $count=0
    while($stack.Count){
        $folder=$stack.Pop()
        $count+=$folder.Items.Count
        for($i=1;$i -le $folder.Folders.Count;$i++){$stack.Push($folder.Folders.Item($i))}
    }
    Write-Output "Outlook count $count expected $target"
    if($count -ne $target){throw 'Outlook count mismatch'}
}
function Test-SpecialVolume($name,$root){
    $count=0
    $hidden=0
    $embedded=0
    $stack=New-Object System.Collections.Stack
    $stack.Push($root)
    while($stack.Count){
        $folder=$stack.Pop()
        for($i=1;$i -le $folder.Folders.Count;$i++){$stack.Push($folder.Folders.Item($i))}
        if(!$folder.Items.Count){continue}
        $count+=$folder.Items.Count
        if($PstOnly){Test-ArchiveFolderSearch $name $folder @(foreach($entry in $folder.Items){$entry.Subject})}
        if($expected[$name] -eq 'associated'){
            if($folder.Name -eq 'Scale archive 1'){$hidden+=$folder.GetTable('',1).GetRowCount()}
        }else{
            for($i=1;$i -le $folder.Items.Count;$i++){
                $message=$folder.Items.Item($i)
                for($j=1;$j -le $message.Attachments.Count;$j++){
                    if($message.Attachments.Item($j).Type -eq 5){$embedded++}
                }
            }
        }
    }
    Write-Output "$name normal=$count hidden=$hidden embedded=$embedded"
    if($expected[$name] -eq 'associated'){
        $normal=if($name -eq 'with-hidden'){5}else{2}
        if($count -ne $normal -or $hidden -ne 1){throw 'Associated population'}
    }elseif($count -ne 21 -or $embedded -ne 3){throw 'Embedded population'}
}
function Test-ExtendedVolume($name,$root,$dir){
    $branches=if($name -eq 'partial'){'PST 1';'PST 2'}elseif($name -eq 'typed'){'Merged'}else{'PST 1'}
    $population=@()
    foreach($branch in $branches){
        $top=$root.Folders.Item($branch).Folders.Item('Top of Personal Folders')
        $leaves=@()
        if($name -like 'by-folder-*' -or ($name -eq 'partial' -and $branch -eq 'PST 1')){
            if($name -ne 'by-folder-2'){
                $team=$top.Folders.Item('Team A')
                if($team.Folders.Item('Empty').Items.Count -ne 0){throw 'Expected empty directory'}
                $leaves+=$team.Folders.Item('Contracts')
            }
            if($name -ne 'by-folder-1'){$leaves+=$top.Folders.Item('Team B').Folders.Item('Contracts')}
        }else{
            for($i=1;$i -le $top.Folders.Count;$i++){
                $child=$top.Folders.Item($i)
                if($child.Items.Count -gt 0){$leaves+=$child}
            }
        }
        foreach($folder in $leaves){
            if($PstOnly){Test-ArchiveFolderSearch $name $folder @(foreach($entry in $folder.Items){$entry.Subject})}
            for($j=1;$j -le $folder.Items.Count;$j++){
                $msg=$folder.Items.Item($j)
                if($msg.Attachments.Count -ne 1){throw 'Expected single attachment'}
                $file=Join-Path $dir.FullName ([guid]::NewGuid().ToString()+'.bin')
                try{
                    $msg.Attachments.Item(1).SaveAsFile($file)
                    $data=[IO.File]::ReadAllBytes($file)
                }finally{if([IO.File]::Exists($file)){[IO.File]::Delete($file)}}
                if($data.Length -ne 12000){throw 'Attachment size'}
                if($name -match '^limit-(\d)$'){
                    $part=[int]$Matches[1]
                    if($msg.Subject -notmatch '^Recovery sample (\d{4})$'){throw 'Serial'}
                    $serial=[int]$Matches[1]
                    if(!$msg.Body.StartsWith("Synthetic archive message $($Matches[1])")){throw 'Body'}
                    for($k=0;$k -lt $data.Length;$k++){
                        if($data[$k] -ne (($k*31+$serial) -band 255)){throw 'Attachment bytes'}
                    }
                    $population+=$serial
                }else{
                    if($msg.Body.TrimEnd() -ne ('A'*12000)){throw 'Body'}
                    if($branch -eq 'PST 2'){
                        if($msg.Subject -ne 'Synthetic GUI item'){throw 'Damaged store population'}
                        $population+='X'
                    }else{
                        if($msg.Subject -notmatch '^Recovery sample ([ABC])$'){throw 'Subject'}
                        $population+=$Matches[1]
                    }
                    if($name -eq 'typed' -and $data[11] -eq 66){$data[11]=90}
                    if([Text.Encoding]::ASCII.GetString($data) -cne ('Z'*12000)){throw 'Attachment bytes'}
                }
            }
        }
    }
    $want=switch ($name){
        'by-folder-1'{'ABC'} 'by-folder-2'{'C'} 'partial'{'ABCCXX'} 'typed'{'AAB'}
        default{((5*$part-4)..(5*$part)) -join ''}
    }
    if((($population|Sort-Object) -join '') -ne $want){throw "Unexpected population $population for $name"}
    Write-Output "$name OK $($population.Count)"
}
if(!$Session){
$profile='OpenMailStudio-accept-'+[guid]::NewGuid().ToString('N').Substring(0,8)
if($ReuseTestProfile){
    if($ReuseTestProfile -eq $default -or !(Test-Path -LiteralPath "$key\Profiles\$ReuseTestProfile")){throw 'Not an isolated profile'}
    $profile=$ReuseTestProfile
}
$dir=New-Item -ItemType Directory -Path (Join-Path $base $profile)
$hash=@{}
foreach($name in $expected.Keys){
    $original=Get-ArchiveOriginal $name
    $hash[$name]=(Get-FileHash -LiteralPath $original).Hash
    $copy=Join-Path $dir.FullName ($name+'.pst')
    Copy-Item -LiteralPath $original -Destination $copy
    if((Get-FileHash -LiteralPath $copy).Hash -ne $hash[$name]){throw 'Copy differs'}
    if(!$CountOnly){Write-Output "$name $($hash[$name])"}
}
foreach($pass in 1,2){
    $proc=Start-ArchiveTestOutlook $exe $profile ($pass -eq 1 -and !$ReuseTestProfile)
    $extra=@()
    if($CountOnly){$extra+='-CountOnly'}
    if($Mcp){$extra+='-Mcp'}
    if($PstOnly){$extra+='-PstOnly'}
    & powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File $PSCommandPath -Corpus $base -Session $profile -Owned $proc.Id @extra
    if($LASTEXITCODE){throw 'Content check failed'}
    if(!$proc.WaitForExit(35000)){throw 'Outlook did not exit'}
    Write-Output "Outlook exited pass $pass"
}
foreach($name in $expected.Keys){
    if((Get-FileHash -LiteralPath (Get-ArchiveOriginal $name)).Hash -ne $hash[$name]){throw 'Authority changed'}
}
if((Get-ItemPropertyValue -LiteralPath $key -Name DefaultProfile) -ne $default){throw 'Default profile changed'}
Write-Output "Authority hashes and default unchanged. Test profile $profile"
}else{
    if($Session -notmatch '^OpenMailStudio-accept-[0-9a-f]{8}$' -or (Get-Process OUTLOOK).Id -ne $Owned){throw 'Wrong process'}
    $profile=$Session
    $dir=Get-Item -LiteralPath (Join-Path $base $profile)
    $proc=Get-Process -Id $Owned
    $app=New-Object -ComObject Outlook.Application
    $ns=$app.GetNamespace('MAPI')
    if($ns.CurrentProfileName -ne $profile){throw 'Test profile mismatch'}
    try{
        if($ns.Accounts.Count -ne 0){throw 'Test profile has accounts'}
        Write-Output ("Outlook "+(Get-Process -Id $proc.Id).FileVersion)
        foreach($name in $expected.Keys){
            Write-Output "Mounting $name"
            $copy=Join-Path $dir.FullName ($name+'.pst')
            Write-Output 'Adding copy'
            $ns.AddStoreEx([string]$copy,2)
            Write-Output 'Copy added'
            $store=$null
            for($i=1;$i -le $ns.Stores.Count;$i++){
                $candidate=$ns.Stores.Item($i)
                if($candidate.FilePath -eq $copy){$store=$candidate;break}
            }
            if(!$store){throw 'Test store missing'}
            $root=$store.GetRootFolder()
            try{
                if($Mcp){
                    Test-McpVolume $root $name $dir
                    continue
                }
                if($CountOnly){
                    Test-Counts $root $expected[$name]
                    continue
                }
                if($expected[$name] -in 'associated','embedded'){
                    Test-SpecialVolume $name $root
                    continue
                }
                if($expected[$name] -eq 'extended'){
                    Test-ExtendedVolume $name $root $dir
                    continue
                }
                $branches=switch ($name){'selected'{'Imported OST'} 'combined'{'Merged'} 'merged'{'PST 1';'PST 2'} default{'PST 1'}}
                $letters=@()
                $variants=0
                Write-Output 'Reading folders'
                foreach($branch in $branches){
                    $folder=$root.Folders.Item($branch).Folders.Item('Top of Personal Folders').Folders.Item('M7 synthetic corpus')
                    Write-Output ("Message count "+$folder.Items.Count)
                    if($PstOnly){
                        $wanted=if($name -eq 'merged'){if($branch -eq 'PST 1'){'ABC'}else{'AB'}}else{$expected[$name]}
                        Test-ArchiveFolderSearch $name $folder @(foreach($letter in $wanted.ToCharArray()){"Recovery sample $letter"})
                    }
                    for($j=1;$j -le $folder.Items.Count;$j++){
                        $entry=$folder.Items.Item($j)
                        $msg=$ns.GetItemFromID($entry.EntryID,$store.StoreID)
                        if($msg.Subject -notmatch '^Recovery sample ([ABC])$'){throw 'Subject'}
                        $letters+=$Matches[1]
                        if($msg.SenderName -ne 'Synthetic sender' -or $msg.Body.TrimEnd() -ne ('A'*12000)){throw 'Body or sender'}
                        Write-Output 'Checking recipient'
                        if($msg.Recipients.Count -ne 1 -or $msg.Recipients.Item(1).Name -ne 'Example'){throw 'Recipient'}
                        Write-Output 'Checking payload'
                        if($msg.Attachments.Count -ne 1 -or $msg.Attachments.Item(1).FileName -ne 'synthetic.bin'){throw 'Attachment metadata'}
                        $leaf=Join-Path $dir.FullName ([guid]::NewGuid().ToString()+'.bin')
                        try{
                            $msg.Attachments.Item(1).SaveAsFile($leaf)
                            $data=[IO.File]::ReadAllBytes($leaf)
                            if($data[11] -eq 66){$variants++;$data[11]=90}
                            if($data.Length -ne 12000 -or [Text.Encoding]::ASCII.GetString($data) -cne ('Z'*12000)){throw 'Payload'}
                        }finally{if([IO.File]::Exists($leaf)){[IO.File]::Delete($leaf)}}
                    }
                }
                if((($letters|Sort-Object) -join '') -ne $expected[$name] -or $variants -ne [int]($name -in 'merged','combined')){throw 'Population'}
                Write-Output "$name OK $($letters.Count)"
            }finally{Write-Output 'Unmounting';$ns.RemoveStore($root)}
        }
    }catch{
        Write-Output $_.Exception.Message
        throw
    }finally{
        $app.Quit()
    }
}
