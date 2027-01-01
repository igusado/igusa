@echo off
setlocal
cd /d "%~dp0"
set "APPS=plain_editor_example styled_editor_example compound_editor_example markdown_editor_example text_editor_test"
rem Delete the exe files first: this fails while an app is running.
for %%A in (%APPS%) do (
    if exist "build\Release\%%A.exe" del /q "build\Release\%%A.exe"
    if exist "build\Release\%%A.exe" (
        echo ERROR: %%A.exe is in use. Close it and try again.
        exit /b 1
    )
)
for %%A in (%APPS% editor_example_ui igusa) do call :remove "build\%%A.dir\Release" || exit /b 1
call :remove "build\Release" || exit /b 1
call :remove "build\x64\Release" || exit /b 1
echo Release build removed.
exit /b 0

:remove
if exist %1 rmdir /s /q %1
if exist %1 (
    echo ERROR: could not delete %1
    exit /b 1
)
exit /b 0
