@echo off
rem Build with Visual Studio (run from a Developer Command Prompt)
rc /nologo ElfMn1Toggle.rc
cl /utf-8 /O2 /W3 /DUNICODE /D_UNICODE ElfMn1Toggle.c ElfMn1Toggle.res /link /SUBSYSTEM:WINDOWS user32.lib shell32.lib comctl32.lib /OUT:ElfMn1Toggle.exe
