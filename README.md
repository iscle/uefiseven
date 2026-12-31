# UefiSeven
## Summary
UefiSeven is an efi module that enables Windows 7 to boot under UEFI Class 3 systems.

Windows 7 does not fully support UEFI and relies on legacy BIOS interrupt 10 (Int10h) during initial graphics initialization.
On computers without proper legacy support Windows 7 might freeze on 'Starting Windows' screen or fail with error code 0xc000000d.
Some motherboards have 'CSM' or 'legacy' boot options to fix this problem but it is getting increasingly rare as Intel decided to get rid of legacy BIOS support by 2020, and the option is virtually non-existent on consumer mobile devices.
UefiSeven installs a minimal Int10h handler in the memory before Windows boots up so that the boot process do not fail because of the missing interrupt.

UefiSeven also contains a hack to enable screen output on hardwares that do not natively support 1024x768 as is needed by Windows Installer.
On screens that are bigger than that, such as 1366x768 and 1440x900 panels of Early 2015 MacBook Air, Windows is shown in the center of the screen until a native graphics driver is installed.
UefiSeven also makes Windows 7 accept disks with sectors bigger than 512 bytes, such as SSDs with 4096-byte sectors. The kernel refuses to start from them,
so this check is skipped in memory if there is such a disk. No files are changed. The EFI partition needs at least 65525 clusters there,
which is 256 MB with 4096-byte sectors, and has to be created before running Windows Setup.
Int10h handler comes with a macro, when enabled before compiling, that will enable serial console output which can be used to debug the handler itself.

## Usage instructions
1. Prepare Windows 7 installation USB Drive
2. Rename bootx64.efi at (UsbDrive)\EFI\Boot\ to bootx64.original.efi
3. Unpack bootx64.efi from UefiSeven archive and copy it to (UsbDrive)\EFI\Boot\
4. Finish initial installation and wait for reboot prompt
5. Power off computer
6. Rename bootmgfw.efi at (HDD)\EFI\Microsoft\Boot\ to bootmgfw.original.efi
7. Copy UefiSeven bootx64.efi to (HDD)\EFI\Microsoft\Boot\bootmgfw.efi using EFI shell

## Settings
Settings can be applied by placing UefiSeven.ini file in the directory containing the main efi file.
Refer to the sample configuration file for available options.

## Build instructions
Requires an [edk2](https://github.com/tianocore/edk2) tree. All files that were removed from edk2 are included here, so recent versions work as well.

    git clone https://github.com/iscle/uefiseven
    (Copy or symlink UefiSevenPkg to the edk2 directory)
    source ./edksetup.sh
    make -C BaseTools/
    build -a X64 -t GCC -b RELEASE -p UefiSevenPkg/UefiSevenPkg.dsc

Use `-t GCC5` with edk2-stable202511 and older. The binary is placed in `Build/UefiSeven/RELEASE_GCC/X64/UefiSeven.efi`, rename it to `bootx64.efi`.

## Changes
### Unreleased
* Make it possible to start Windows 7 from disks with sectors bigger than 512 bytes
* Show the boot animation on screens that do not support 1024x768 but are bigger than that

### 1.32
* Remove dead code: disabled logo animation, UGA support that could never work, unused helpers
* Build the Int10h handler as a part of the module, no need to regenerate a header after changing it
* Replace the INI parser with a small one. A malformed line no longer makes the whole file ignored, section names do not matter
* `skiperrors` also skips the prompt shown when Windows Boot Manager is missing or can not be started
* IntelFrameworkPkg and bundled build configuration are no longer needed

### 1.31
* Do not show a warning and wait for Enter on screens that do not support 1024x768 but are bigger than that
* Show Windows in the center of such screens again instead of the top left corner, and clear the rest of the screen
* Fix detection of write-protected VGA ROM memory in optimized builds, which left the Int10h handler uninstalled
* Int10h handler reports unknown functions and modes as unsupported instead of hanging, and accepts requests to preserve display memory
* Report all fields of VESA mode information instead of leaving garbage in some of them
* Refuse to use framebuffers that VESA can not describe, such as those above 4GB
* Fix use of an uninitialized handle if Windows Boot Manager could not be loaded, and report the failure to the firmware
* Pass load options on to Windows Boot Manager
* Do not clear the list of video modes off the screen in verbose mode
* Fix build with current edk2

## Credits
* Original VgaShim project
* OVMF project
* EDK II project
