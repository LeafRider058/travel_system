# scripts/create_root_shortcut.ps1
# Generates a native Windows .lnk shortcut in the outermost project folder
# pointing to build\bin\travel_system.exe with the custom TravelAI icon.
param(
    [string]$ProjectRoot = (Split-Path -Parent $PSScriptRoot)
)

$exePath = Join-Path $ProjectRoot "build\bin\travel_system.exe"
$iconPath = Join-Path $ProjectRoot "resources\app_icon.ico"
$shortcutPath = Join-Path $ProjectRoot "智游·个性化旅游系统.lnk"

if (-not (Test-Path $exePath)) {
    Write-Warning "Executable not found: $exePath"
    exit 0
}

$wsh = New-Object -ComObject WScript.Shell
$sc = $wsh.CreateShortcut($shortcutPath)
$sc.TargetPath = $exePath
$sc.WorkingDirectory = $ProjectRoot
$sc.Description = "智游 · 个性化旅游系统 (C++17 / Qt 6)"
if (Test-Path $iconPath) {
    $sc.IconLocation = "$iconPath,0"
} else {
    $sc.IconLocation = "$exePath,0"
}
$sc.Save()
Write-Output "Created root launcher shortcut: $shortcutPath"
