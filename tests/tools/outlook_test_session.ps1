# Windows PowerShell launched on the isolated QA desktop may not auto-load
# Get-FileHash. Use the copy shipped with this PowerShell installation.
Import-Module "$PSHOME\Modules\Microsoft.PowerShell.Utility\Microsoft.PowerShell.Utility.psd1" -ErrorAction Stop

function Test-ArchiveFolderSearch {
    param([string]$Label, $Folder, [string[]]$Subjects)
    # Check both Outlook folder APIs against the expected multiplicities and a miss.
    $counts = @{'Recovery sample D'=0}
    foreach ($subject in $Subjects) { $counts[$subject]++ }
    foreach ($subject in $counts.Keys) {
        $query = "[Subject] = '" + $subject.Replace("'","''") + "'"
        $restrictedCount = $Folder.Items.Restrict($query).Count
        $found = $Folder.Items.Find($query)
        if ($restrictedCount -ne $counts[$subject] -or [bool]$found -ne ($counts[$subject] -gt 0)) {
            throw "Search mismatch in $Label for $subject"
        }
        if ($found -and $found.Subject -ne $subject) { throw 'Unexpected search result' }
    }
    Write-Output "Find and Restrict verified $Label $($Folder.Name) queries=$($counts.Count)"
}

function Start-ArchiveTestOutlook {
    param([string]$Executable, [string]$TestProfile, [bool]$CreateProfile)
    if ($TestProfile -notmatch '^OpenMailStudio-accept-[0-9a-f]{8}$') { throw 'Expected an isolated test profile' }
    if (Get-Process OUTLOOK -ErrorAction SilentlyContinue) { throw 'Outlook already active' }
    $mode = if ($CreateProfile) { '/PIM' } else { '/profile' }
    $process = Start-Process -FilePath $Executable -WindowStyle Hidden -ArgumentList @($mode,$TestProfile) -PassThru
    $deadline = [datetime]::UtcNow.AddSeconds(60)
    $python = Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    do {
        Start-Sleep -Milliseconds 500
        $process.Refresh()
        if ($process.HasExited) { break }
        if ($process.MainWindowTitle -match ' - (Microsoft )?Outlook$') { return $process }
        # MainWindowTitle may point at the IME on an isolated desktop.
        if ($python) {
            try {
                & $python.Source -c "import win32gui as g,win32process as p,sys; w=[];g.EnumWindows(lambda h,_:w.append(h) if p.GetWindowThreadProcessId(h)[1]==int(sys.argv[1]) and g.GetClassName(h)=='rctrl_renwnd32' and g.IsWindowVisible(h) and g.GetWindowText(h).endswith('Outlook') else None,None);sys.exit(0 if w else 1)" $process.Id 2>$null
                if ($LASTEXITCODE -eq 0) { return $process }
            } catch {
                # PowerShell 5.1 can turn stderr from a missing pywin32 into a
                # terminating error. Keep waiting for the native title check.
                $python = $null
            }
        }
    } until ([datetime]::UtcNow -gt $deadline)
    throw 'Test Outlook Explorer was not ready'
}
