@echo off
rem 双击或命令行运行都可以：flash.cmd [COM口]
rem 绕过 PowerShell 脚本执行策略
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash.ps1" %*
