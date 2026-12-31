/** @file

  Copyright (c) 2020, Seungjoo Kim
  Copyright (c) 2016, Dawid Ciecierski

  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

**/

#include "Display.h"
#include "Filesystem.h"
#include "SectorSize.h"
#include "Util.h"
#include "Version.h"
#include "VgaRom.h"

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include <Protocol/LoadedImage.h>


#define DEBUG_MESSAGE_LENGTH  1024

STATIC EFI_HANDLE                  mUefiSevenImage;
STATIC EFI_LOADED_IMAGE_PROTOCOL   *mUefiSevenImageInfo;
STATIC CHAR16                      *mEfiFilePath;
STATIC EFI_FILE_HANDLE             mVolumeRoot;
STATIC EFI_FILE_HANDLE             mLogFile;

STATIC BOOLEAN                     mVerboseMode;
STATIC BOOLEAN                     mSkipErrors;
STATIC BOOLEAN                     mForceFakeVesa;
STATIC BOOLEAN                     mLogToFile;

STATIC CONST struct {
  CONST CHAR8   *Name;
  BOOLEAN       *Value;
} mSettings[] = {
  { "skiperrors",     &mSkipErrors    },
  { "force_fakevesa", &mForceFakeVesa },
  { "verbose",        &mVerboseMode   },
  { "logfile",        &mLogToFile     }
};


/**
  Prints a message to screen, if it is an error or in verbose mode, and to the
  log file if there is one. Use PrintDebug and PrintError macros to call it.

**/
VOID
EFIAPI
PrintFuncNameMessage (
  IN CONST  BOOLEAN   IsError,
  IN CONST  CHAR8     *FuncName,
  IN CONST  CHAR16    *FormatString,
  ...
  )
{
  VA_LIST         Marker;
  STATIC CHAR16   Buffer[DEBUG_MESSAGE_LENGTH];
  STATIC CHAR8    LogBuffer[DEBUG_MESSAGE_LENGTH];
  UINTN           Size;

  if (!IsError && !mVerboseMode && (mLogFile == NULL)) {
    return;
  }

  VA_START (Marker, FormatString);
  UnicodeVSPrint (Buffer, sizeof (Buffer), FormatString, Marker);
  VA_END (Marker);

  if (IsError || mVerboseMode) {
    SwitchToText ();
    gST->ConOut->SetAttribute (gST->ConOut, EFI_DARKGRAY);
    AsciiPrint ("%.10a ", FuncName);
    gST->ConOut->SetAttribute (gST->ConOut, IsError ? EFI_YELLOW : EFI_LIGHTGRAY);
    gST->ConOut->OutputString (gST->ConOut, Buffer);
    gST->ConOut->SetAttribute (gST->ConOut, EFI_LIGHTGRAY);
  }

  if (mLogFile != NULL) {
    Size = AsciiSPrint (LogBuffer, sizeof (LogBuffer), "%a: %s", FuncName, Buffer);
    mLogFile->Write (mLogFile, &Size, LogBuffer);
    mLogFile->Flush (mLogFile);
  }
}


STATIC
VOID
WaitForEnter (
  VOID
  )
{
  EFI_STATUS      Status;
  EFI_INPUT_KEY   Key;
  UINTN           EventIndex;

  gST->ConIn->Reset (gST->ConIn, FALSE);
  do {
    gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &EventIndex);
    Status = gST->ConIn->ReadKeyStroke (gST->ConIn, &Key);
  } while (EFI_ERROR (Status) || (Key.UnicodeChar != CHAR_CARRIAGE_RETURN));
}


/**
  Lets the user read error messages unless they asked us to skip them.

**/
STATIC
VOID
PauseAfterError (
  VOID
  )
{
  if (!mSkipErrors) {
    PrintError (L"Press Enter to continue.\n");
    WaitForEnter ();
  }
}


/**
  Reads settings from UefiSeven.ini or, if it does not exist, enables those that
  have a corresponding file, eg. UefiSeven.verbose. The last value wins if there
  are more, section names are ignored.

**/
STATIC
VOID
ReadSettings (
  VOID
  )
{
  CHAR16  *FilePath;
  CHAR8   *Text;
  CHAR8   *Line;
  CHAR16  FileName[32];
  UINTN   NameLength;
  UINTN   i;

  FilePath = ReplacePathEnding (mEfiFilePath, L'\\', L"UefiSeven.ini");
  if (FilePath == NULL) {
    return;
  }
  Text = FileReadText (mVolumeRoot, FilePath);
  FreePool (FilePath);

  if (Text == NULL) {
    for (i = 0; i < ARRAY_SIZE (mSettings); i++) {
      UnicodeSPrint (FileName, sizeof (FileName), L"UefiSeven.%a", mSettings[i].Name);
      FilePath = ReplacePathEnding (mEfiFilePath, L'\\', FileName);
      if (FilePath != NULL) {
        *mSettings[i].Value = FileExists (mVolumeRoot, FilePath);
        FreePool (FilePath);
      }
    }
    return;
  }

  for (Line = Text; *Line != '\0'; ) {
    while ((*Line == ' ') || (*Line == '\t')) {
      Line++;
    }
    for (i = 0; i < ARRAY_SIZE (mSettings); i++) {
      NameLength = AsciiStrLen (mSettings[i].Name);
      if (AsciiStrnCmp (Line, mSettings[i].Name, NameLength) == 0) {
        Line += NameLength;
        while ((*Line == ' ') || (*Line == '\t')) {
          Line++;
        }
        if (*Line == '=') {
          *mSettings[i].Value = (AsciiStrDecimalToUintn (Line + 1) == 1);
        }
        break;
      }
    }
    while ((*Line != '\0') && (*Line++ != '\n')) {
    }
  }
  FreePool (Text);
}


/**
  Creates an empty log file. PrintDebug and PrintError use it from now on.

**/
STATIC
VOID
OpenLogFile (
  VOID
  )
{
  CHAR16            *FilePath;
  EFI_FILE_HANDLE   OldFile;

  FilePath = ReplacePathEnding (mEfiFilePath, L'\\', L"UefiSeven.log");
  if (FilePath != NULL) {
    OldFile = FileOpen (mVolumeRoot, FilePath, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE);
    if (OldFile != NULL) {
      OldFile->Delete (OldFile);
    }
    mLogFile = FileOpen (mVolumeRoot, FilePath, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE);
    FreePool (FilePath);
  }
}


/**
  Switches to 1024x768, which is what Windows 7 needs, or makes it believe that
  we did.

**/
STATIC
VOID
SetUpDisplay (
  VOID
  )
{
  if (EFI_ERROR (InitializeDisplay ())) {
    PauseAfterError ();
    return;
  }

  SwitchVideoMode (VESA_WIDTH, VESA_HEIGHT);
  PrintVideoInfo ();
  if ((mDisplayInfo.HorizontalResolution == VESA_WIDTH) && (mDisplayInfo.VerticalResolution == VESA_HEIGHT)) {
    return;
  }

  if ((mDisplayInfo.HorizontalResolution >= VESA_WIDTH) && (mDisplayInfo.VerticalResolution >= VESA_HEIGHT)) {
    //
    // The whole image fits on screen, eg. 1366x768 and 1440x900 panels
    // of MacBook Air. Nothing to worry the user about.
    //
    PrintDebug (L"Display can not be switched to %ux%u but is big enough to show it centered\n",
      VESA_WIDTH, VESA_HEIGHT);
  } else {
    PrintError (L"Current display does not seem to support changing to %ux%u resolution\n", VESA_WIDTH, VESA_HEIGHT);
    PrintError (L"which is the minimum requirement of Windows 7.\n");
    PrintError (L"It is likely that Windows might fail to boot even with the handler installed.\n");
    PrintError (L"A 'hack' that forces the display driver to work will be tried.\n");
    PrintError (L"The display might be glitchy but it will be able to provide a workable screen.\n");
    PauseAfterError ();
  }

  // Leave the screen alone in verbose mode so that messages can be read
  if (!mVerboseMode) {
    ClearScreen ();
  }
  ForceVideoModeHack (VESA_WIDTH, VESA_HEIGHT);
}


/**
  Checks for the BCD Bootmgr GUID, { 9DEA862C-5CDD-4E70-ACC1-F32B344D4795 },
  which is present in bootmgfw/bootmgr (and on Win >= 8 also winload.[exe|efi]).
  Adapted from EfiGuard.

**/
STATIC
BOOLEAN
IsWindowsBootManager (
  IN  EFI_LOADED_IMAGE_PROTOCOL   *Image
  )
{
  UINT64  Offset;

  if (Image->ImageCodeType != EfiLoaderCode) {
    return FALSE;
  }

  // ScanGuid would only find it at addresses that are multiples of 16
  for (Offset = 0; Offset + sizeof (EFI_GUID) <= Image->ImageSize; Offset += 8) {
    if (CompareGuid ((CONST EFI_GUID *)((UINT8 *)Image->ImageBase + Offset), &gBcdWindowsBootmgrGuid)) {
      return TRUE;
    }
  }

  return FALSE;
}


/**
  Starts Windows Boot Manager, which is expected next to our own file and has
  the same name except for .original.efi extension.

**/
STATIC
EFI_STATUS
StartBootManager (
  VOID
  )
{
  EFI_STATUS                  Status;
  CHAR16                      *FilePath;
  EFI_DEVICE_PATH_PROTOCOL    *DevicePath;
  EFI_HANDLE                  Image = NULL;
  EFI_LOADED_IMAGE_PROTOCOL   *ImageInfo;
  EFI_INPUT_KEY               Key;

  FilePath = (mEfiFilePath != NULL) ? ReplacePathEnding (mEfiFilePath, L'.', L"original.efi") : NULL;
  if (!FileExists (mVolumeRoot, FilePath)) {
    PrintError (L"Could not find Windows Boot Manager at '%s'\n", (FilePath != NULL) ? FilePath : L"(unknown)");
    if (FilePath != NULL) {
      FreePool (FilePath);
    }
    return EFI_NOT_FOUND;
  }

  //
  // Make it possible to enter boot options of Windows Boot Manager.
  //
  if (!mVerboseMode
    && !EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))
    && (Key.ScanCode == SCAN_F8)
    )
  {
    PrintError (L"F8 keypress detected, switching to text mode\n");
    PrintError (L"Press Enter to continue and then immediately press F8 again\n");
    WaitForEnter ();
    gBS->Stall (1000 * 1000);
  }

  DevicePath = FileDevicePath (mUefiSevenImageInfo->DeviceHandle, FilePath);
  Status = gBS->LoadImage (TRUE, mUefiSevenImage, DevicePath, NULL, 0, &Image);
  if (DevicePath != NULL) {
    FreePool (DevicePath);
  }
  if (EFI_ERROR (Status)) {
    PrintError (L"Unable to load '%s' (error: %r)\n", FilePath, Status);
    // It may have been loaded but not allowed to start by Secure Boot
    if (Status != EFI_SECURITY_VIOLATION) {
      Image = NULL;
    }
  } else {
    Status = gBS->HandleProtocol (Image, &gEfiLoadedImageProtocolGuid, (VOID **)&ImageInfo);
    if (EFI_ERROR (Status) || !IsWindowsBootManager (ImageInfo)) {
      PrintError (L"'%s' is not Windows Boot Manager\n", FilePath);
      Status = EFI_UNSUPPORTED;
    }
  }
  FreePool (FilePath);
  if (EFI_ERROR (Status)) {
    if (Image != NULL) {
      gBS->UnloadImage (Image);
    }
    return Status;
  }

  // Load options we were given are meant for Windows Boot Manager
  ImageInfo->LoadOptions      = mUefiSevenImageInfo->LoadOptions;
  ImageInfo->LoadOptionsSize  = mUefiSevenImageInfo->LoadOptionsSize;

  if (mVerboseMode) {
    PrintDebug (L"Ready to start Windows Boot Manager, press Enter to continue\n");
    WaitForEnter ();
    gBS->Stall (1000 * 1000); // allows to press F8 in time
  }

  AllowLargeSectors ();
  Status = gBS->StartImage (Image, NULL, NULL);
  UndoAllowLargeSectors ();
  if (EFI_ERROR (Status)) {
    PrintError (L"Unable to start Windows Boot Manager (error: %r)\n", Status);
  }

  return Status;
}


/**
  Finds out where we were started from.

  @retval EFI_SUCCESS       mUefiSevenImageInfo, mVolumeRoot and mEfiFilePath
                            are valid.

**/
STATIC
EFI_STATUS
LocateSelf (
  VOID
  )
{
  EFI_STATUS                        Status;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL   *Volume;

  Status = gBS->HandleProtocol (mUefiSevenImage, &gEfiLoadedImageProtocolGuid, (VOID **)&mUefiSevenImageInfo);
  if (!EFI_ERROR (Status)) {
    Status = gBS->HandleProtocol (mUefiSevenImageInfo->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Volume);
  }
  if (!EFI_ERROR (Status)) {
    Status = Volume->OpenVolume (Volume, &mVolumeRoot);
  }
  if (!EFI_ERROR (Status)) {
    mEfiFilePath = ConvertDevicePathToText (mUefiSevenImageInfo->FilePath, FALSE, FALSE);
    if (mEfiFilePath == NULL) {
      Status = EFI_NOT_FOUND;
    } else {
      PathCleanUpDirectories (mEfiFilePath);
    }
  }
  if (EFI_ERROR (Status)) {
    PrintError (L"Unable to locate our own file (error: %r)\n", Status);
  }

  return Status;
}


/**
  The entry point for the application.

  @param[in] ImageHandle    The firmware allocated handle for the EFI image.
  @param[in] SystemTable    A pointer to the EFI System Table.

  @retval EFI_SUCCESS       Windows Boot Manager was started and returned
                            successfully.
  @retval other             Windows Boot Manager could not be started or
                            returned an error.

**/
EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE         ImageHandle,
  IN EFI_SYSTEM_TABLE   *SystemTable
  )
{
  EFI_STATUS      Status;
  EFI_INPUT_KEY   Key;

  // Has to be the first thing we do
  ClaimIvt ();

  mUefiSevenImage = ImageHandle;
  if (!EFI_ERROR (LocateSelf ())) {
    ReadSettings ();
    if (mLogToFile) {
      OpenLogFile ();
    }

    // Verbose mode can also be enabled by holding 'v'
    if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key)) && (Key.UnicodeChar == L'v')) {
      mVerboseMode = TRUE;
    }
    PrintDebug (L"UefiSeven %s\n", VERSION);
    if (mVerboseMode) {
      PrintDebug (L"You are running in verbose mode, press Enter to continue\n");
      WaitForEnter ();
    }

    SetUpDisplay ();

    //
    // If an Int10h handler exists there either is a real
    // VGA ROM in operation or we installed the shim before.
    //
    if (!mForceFakeVesa && IsInt10hHandlerDefined ()) {
      PrintDebug (L"Int10h already has a handler, no further action required\n");
    } else if (EFI_ERROR (InstallInt10hHandler ())) {
      PrintError (L"Int10h handler could not be installed, Windows might fail to boot\n");
      PauseAfterError ();
    }
  }

  Status = StartBootManager ();
  if (EFI_ERROR (Status)) {
    PauseAfterError ();
  }

  if (mEfiFilePath != NULL) {
    FreePool (mEfiFilePath);
  }
  if (mLogFile != NULL) {
    mLogFile->Close (mLogFile);
  }
  if (mVolumeRoot != NULL) {
    mVolumeRoot->Close (mVolumeRoot);
  }

  return Status;
}
