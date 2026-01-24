@echo off
REM PARANOISE 5.0 - Quick Build & Upload Script for PlatformIO
echo ========================================
echo   PARANOISE 5.0 - PlatformIO Upload
echo ========================================
echo.

cd C:\Users\dpott\Documents\PlatformIO\Projects\PARANOISE

echo Building and uploading to COM4...
pio run --target upload --upload-port COM4

if %ERRORLEVEL% EQU 0 (
    echo.
    echo ========================================
    echo   Upload Successful!
    echo ========================================
    echo.
    echo Look at your display for:
    echo   1. BLUE flash (test color)
    echo   2. PARANOISE 5.0 interface
    echo.
    echo Press RESET button if display stays black
    echo.
    echo Opening serial monitor in 3 seconds...
    timeout /t 3 /nobreak >nul
    echo.
    pio device monitor --port COM4 --baud 115200
) else (
    echo.
    echo Build or upload failed!
    echo Check the error messages above.
    pause
)
