' One-click silent desktop launcher for Travel System (Windows)
' Double-click this file in the project root folder to launch the GUI without a black CMD window.
Option Explicit

Dim fso, shell, rootDir, exePath, batPath
Set fso = CreateObject("Scripting.FileSystemObject")
Set shell = CreateObject("WScript.Shell")

rootDir = fso.GetParentFolderName(WScript.ScriptFullName)
exePath = rootDir & "\build\bin\travel_system.exe"
batPath = rootDir & "\run.bat"

shell.CurrentDirectory = rootDir

If fso.FileExists(exePath) Then
    ' Launch GUI directly with zero console window
    shell.Run """" & exePath & """", 1, False
Else
    ' First-time launch: run build-and-start script in visible console so user sees progress
    shell.Run """" & batPath & """", 1, False
End If
