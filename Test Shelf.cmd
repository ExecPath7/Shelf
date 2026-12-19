@echo off
cd /d "%~dp0"
echo Testing Shelf in its own temporary folder...
start /wait "" Shelf.exe --selftest Shelf-test.txt
type Shelf-test.txt
pause
