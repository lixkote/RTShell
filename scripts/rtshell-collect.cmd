@echo off
rem run once (turns logs on), restart, repeat the bugs, run again = zip on the desktop
net session >nul 2>&1
if errorlevel 1 (
    powershell -NoProfile -Command "Start-Process -Verb RunAs -FilePath $env:ComSpec -ArgumentList '/c', ([char]34 + [char]34 + '%~f0' + [char]34 + [char]34)"
    exit /b
)
set "SELF=%~f0"
powershell -NoProfile -ExecutionPolicy Bypass -Command "iex ((Get-Content -LiteralPath $env:SELF | Select-Object -Skip 12) -join [char]10)"
echo.
pause
exit /b
$key = 'HKLM:\SOFTWARE\RTShell'
if (!(Test-Path $key)) { Write-Host 'RTShell is not installed here'; return }
$on = (Get-ItemProperty $key -Name Logging -ErrorAction SilentlyContinue).Logging
if ($on -ne 1) {
    Set-ItemProperty $key -Name Logging -Value 1 -Type DWord
    Write-Host 'Logs are on now. Restart Windows, open the start menu, look at the app list,'
    Write-Host 'search for some random text, pin a tile, then run this again.'
    return
}
$dir = Join-Path $env:TEMP 'rtshell-collect'
$zip = Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) 'rtshell-collect.zip'
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
New-Item "$dir\files", "$dir\logs" -ItemType Directory | Out-Null
Copy-Item "$env:ProgramData\RTShell\logs\*.log" "$dir\logs" -ErrorAction SilentlyContinue

# the ones explorer really has loaded
$txt = @("windows: " + [Environment]::OSVersion.Version + "  64bit: " + [Environment]::Is64BitOperatingSystem)
$want = 'explorer.exe', 'twinui.dll', 'authui.dll', 'usercpl.dll', 'uxtheme.dll', 'comctl32.dll', 'explorerframe.dll', 'dui70.dll', 'duser.dll',
    'shell32.dll', 'twinapi.dll', 'twinapi.appcore.dll', 'searchfolder.dll', 'windows.ui.search.dll', 'windows.ui.immersive.dll', 'dwmapi.dll', 'aero.msstyles'
$paths = @()
foreach ($p in Get-Process explorer) { $paths += $p.Modules | ForEach-Object { $_.FileName } }
foreach ($n in $want) { $paths += "$env:windir\System32\$n" }
$paths += "$env:windir\explorer.exe", "$env:windir\Resources\Themes\aero\aero.msstyles"
foreach ($f in ($paths | Sort-Object -Unique)) {
    if (!(Test-Path -LiteralPath $f)) { continue }
    $v = [Diagnostics.FileVersionInfo]::GetVersionInfo($f)
    $txt += '{0}.{1}.{2}.{3}  {4}' -f $v.FileMajorPart, $v.FileMinorPart, $v.FileBuildPart, $v.FilePrivatePart, $f
    $leaf = (Split-Path $f -Leaf).ToLower()
    if ($want -contains $leaf) {
        $sub = if ($f -like "$env:windir\*") { 'windows' } else { 'rtshell' }
        if ($f -like '*\WinSxS\*') { $sub = 'winsxs' }
        New-Item "$dir\files\$sub" -ItemType Directory -Force | Out-Null
        Copy-Item -LiteralPath $f "$dir\files\$sub" -Force
    }
}
$txt | Set-Content "$dir\versions.txt"
if (Test-Path $zip) { Remove-Item $zip -Force }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($dir, $zip)
Remove-Item $dir -Recurse -Force
Set-ItemProperty $key -Name Logging -Value 0 -Type DWord
Write-Host "Done: $zip (logs are off again)"
