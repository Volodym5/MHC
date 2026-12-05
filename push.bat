@echo off
setlocal
cd /d "%~dp0"

git add -A

git diff --cached --quiet
if errorlevel 1 (
    git commit -m "update %date% %time%"
) else (
    echo No local changes to commit.
)

git push
if errorlevel 1 (
    rem First push on a new branch has no upstream yet.
    git push -u origin HEAD
)

echo.
echo Done.
pause
