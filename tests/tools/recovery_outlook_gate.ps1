# Windows PowerShell, with classic Outlook closed. Use a fresh corpus directory
# from pst_recovery_test.py --keep; never attach the independent reader's authority.
param([Parameter(Mandatory=$true)][string]$Corpus,
      [ValidateSet('broken','bad-item','teams','dense')][string[]]$Samples=@('broken','bad-item'),
      [ValidatePattern('^OpenMailStudio-accept-[0-9a-f]{8}$')][string]$ReuseTestProfile)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\outlook_test_session.ps1"
$corpusPath=(Resolve-Path -LiteralPath $Corpus).Path
$exe=(Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\OUTLOOK.EXE').'(default)'
$profile='OpenMailStudio-accept-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$key='HKCU:\Software\Microsoft\Office\16.0\Outlook'
$default=(Get-ItemProperty -LiteralPath $key -ErrorAction SilentlyContinue).DefaultProfile
if($ReuseTestProfile){
    if($ReuseTestProfile -eq $default -or !(Test-Path -LiteralPath "$key\Profiles\$ReuseTestProfile")){throw 'Not an isolated profile'}
    $profile=$ReuseTestProfile
}
$dir=New-Item -ItemType Directory -Path (Join-Path $corpusPath $profile)
$first=$true
foreach($sample in $Samples){
    $file=Join-Path $dir.FullName ('outlook-copy-'+$sample+'.pst')
    $authority=Join-Path $corpusPath ($sample+'-rebuilt.pst')
    $hash=(Get-FileHash -LiteralPath $authority).Hash
    Copy-Item -LiteralPath $authority -Destination $file
    if((Get-FileHash -LiteralPath $file).Hash -ne $hash){throw 'Copy differs before first open'}
    $count=if($sample -eq 'broken'){3}else{2}
    foreach($pass in 1,2){
        $proc=Start-ArchiveTestOutlook $exe $profile ($first -and !$ReuseTestProfile)
        $first=$false
        Write-Output ("Checking "+$sample+" pass "+$pass)
        & powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'recovery_outlook.ps1') -Copy $file -Count $count -Profile $profile -OwnedProcess $proc.Id |
            Tee-Object -FilePath (Join-Path $dir.FullName ($sample+'-'+$pass+'.log'))
        if($LASTEXITCODE -ne 0){throw 'Classic Outlook content check failed'}
        if(!$proc.WaitForExit(35000)){throw 'Classic Outlook did not exit'}
        Write-Output ('Classic Outlook exited after '+$sample+' pass '+$pass)
    }
    if((Get-FileHash -LiteralPath $authority).Hash -ne $hash){throw 'Immutable candidate changed'}
}
if((Get-ItemProperty -LiteralPath $key -ErrorAction SilentlyContinue).DefaultProfile -ne $default){throw 'Default profile changed'}
