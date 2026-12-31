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
#include "Util.h"

#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <Protocol/ConsoleControl.h>


DISPLAY_INFO  mDisplayInfo;

#define MAX_HACKED_GOPS  8

// Instances altered by ForceVideoModeHack
STATIC struct {
  EFI_GRAPHICS_OUTPUT_PROTOCOL              *GOP;
  EFI_GRAPHICS_OUTPUT_PROTOCOL_QUERY_MODE   QueryMode;    // original one
} mHackedGops[MAX_HACKED_GOPS];
STATIC UINTN  mHackedGopCount;


/**
  Stores parameters of the current video mode in mDisplayInfo.

**/
STATIC
VOID
RefreshDisplayInfo (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE   *Mode = mDisplayInfo.GOP->Mode;

  mDisplayInfo.HorizontalResolution  = Mode->Info->HorizontalResolution;
  mDisplayInfo.VerticalResolution    = Mode->Info->VerticalResolution;
  mDisplayInfo.PixelFormat           = Mode->Info->PixelFormat;
  mDisplayInfo.PixelsPerScanLine     = Mode->Info->PixelsPerScanLine;
  mDisplayInfo.FrameBufferBase       = Mode->FrameBufferBase;
  // usually = PixelsPerScanLine * VerticalResolution * BytesPerPixel
  // for MacBookAir7,2: 1536 * 900 * 4 = 5,529,600 bytes
  mDisplayInfo.FrameBufferSize       = Mode->FrameBufferSize;
}


/**
  Scans the system for a Graphics Output Protocol (GOP) compatible adapter and
  stores parameters of its video mode in mDisplayInfo.

  @retval EFI_SUCCESS     An adapter was found.
  @retval other           No compatible adapters were found.

**/
EFI_STATUS
InitializeDisplay (
  VOID
  )
{
  EFI_STATUS    Status;

  Status = gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&mDisplayInfo.GOP);
  if (EFI_ERROR (Status)) {
    Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&mDisplayInfo.GOP);
  }
  if (EFI_ERROR (Status)) {
    mDisplayInfo.GOP = NULL;
    PrintError (L"No display adapters found (error: %r)\n", Status);
    return Status;
  }

  RefreshDisplayInfo ();

  return EFI_SUCCESS;
}


/**
  Switch to a video mode with specified resolution.

  @param[in] Width      Desired screen width.
  @param[in] Height     Desired screen height.

  @retval EFI_SUCCESS   Successfully switched to a desired mode.
  @retval other         Resolution not supported or the graphics adapter
                        failed to switch modes.
**/
EFI_STATUS
SwitchVideoMode (
  IN UINT32  Width,
  IN UINT32  Height
  )
{
  EFI_STATUS                              Status = EFI_UNSUPPORTED;
  EFI_STATUS                              QueryStatus;
  UINT32                                  i;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION    *ModeInfo;
  UINTN                                   SizeOfInfo;
  BOOLEAN                                 IsMatch;

  for (i = 0; EFI_ERROR (Status) && (i < mDisplayInfo.GOP->Mode->MaxMode); i++) {
    QueryStatus = mDisplayInfo.GOP->QueryMode (mDisplayInfo.GOP, i, &SizeOfInfo, &ModeInfo);
    if (EFI_ERROR (QueryStatus)) {
      continue;
    }

    IsMatch = (ModeInfo->HorizontalResolution == Width)
      && (ModeInfo->VerticalResolution == Height)
      && ((ModeInfo->PixelFormat == PixelBlueGreenRedReserved8BitPerColor)
        || (ModeInfo->PixelFormat == PixelRedGreenBlueReserved8BitPerColor));
    if (IsMatch) {
      Status = mDisplayInfo.GOP->SetMode (mDisplayInfo.GOP, i);
      PrintDebug (L"Switching to mode %u with desired %ux%u resolution: %r\n", i, Width, Height, Status);
    }
  }

  RefreshDisplayInfo ();
  gST->ConOut->ClearScreen (gST->ConOut);

  return Status;
}


/**
  Replacement for QueryMode of graphics adapters which describes the current
  mode the way ForceVideoModeHack made it look. Others are left as they are.

  Windows Boot Manager and winload look for 1024x768 in the list of modes, what
  Mode->Info says is not enough for them. If it is not there they carry on
  without graphics and Windows does not show its boot animation.

**/
STATIC
EFI_STATUS
EFIAPI
QueryModeHack (
  IN  EFI_GRAPHICS_OUTPUT_PROTOCOL            *This,
  IN  UINT32                                  ModeNumber,
  OUT UINTN                                   *SizeOfInfo,
  OUT EFI_GRAPHICS_OUTPUT_MODE_INFORMATION    **Info
  )
{
  EFI_STATUS  Status;
  UINTN       i;

  for (i = 0; i < mHackedGopCount; i++) {
    if (mHackedGops[i].GOP == This) {
      Status = mHackedGops[i].QueryMode (This, ModeNumber, SizeOfInfo, Info);
      if (!EFI_ERROR (Status) && (ModeNumber == This->Mode->Mode)) {
        CopyMem (*Info, This->Mode->Info, sizeof (**Info));
      }
      return Status;
    }
  }

  return EFI_INVALID_PARAMETER;
}


/**
  Makes the current video mode look as if it had the specified resolution
  to anyone who asks the graphics adapter about it, which is what makes
  Windows accept it. The image ends up in the center of the screen, or in its
  top left corner if the screen is smaller than the image.

  Parameters in mDisplayInfo still describe the real screen, except for those
  that had to be extended to fit the image.

  @param[in] Width      Desired screen width.
  @param[in] Height     Desired screen height.

**/
VOID
ForceVideoModeHack (
  IN UINT32  Width,
  IN UINT32  Height
  )
{
  EFI_HANDLE                          *Handles;
  UINTN                               HandleCount;
  EFI_GRAPHICS_OUTPUT_PROTOCOL        *GOP;
  EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE   *Mode;
  UINT32                              PixelsPerScanLine;
  UINTN                               ImageSize;
  UINTN                               i;

  if (mDisplayInfo.PixelsPerScanLine == 0) {
    return;
  }

  //
  // The same screen can be available through more than one instance: console
  // has its own on some firmwares while Windows only uses those that have
  // a device path. Find all before changing any as they might share data.
  //
  mHackedGops[0].GOP = mDisplayInfo.GOP;
  mHackedGopCount    = 1;
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiGraphicsOutputProtocolGuid, NULL, &HandleCount, &Handles))) {
    for (i = 0; (i < HandleCount) && (mHackedGopCount < MAX_HACKED_GOPS); i++) {
      if (!EFI_ERROR (gBS->HandleProtocol (Handles[i], &gEfiGraphicsOutputProtocolGuid, (VOID **)&GOP))
        && (GOP != mDisplayInfo.GOP)
        && (GOP->Mode->FrameBufferBase == mDisplayInfo.FrameBufferBase)
        )
      {
        mHackedGops[mHackedGopCount++].GOP = GOP;
      }
    }
    gBS->FreePool (Handles);
  }

  // Scan line can not be shorter than the image, use a multiple if it is
  PixelsPerScanLine = mDisplayInfo.PixelsPerScanLine;
  while (PixelsPerScanLine < Width) {
    PixelsPerScanLine += mDisplayInfo.PixelsPerScanLine;
  }
  ImageSize = (UINTN)PixelsPerScanLine * Height * 4;

  mDisplayInfo.PixelsPerScanLine  = PixelsPerScanLine;
  mDisplayInfo.FrameBufferSize    = MAX (mDisplayInfo.FrameBufferSize, ImageSize);

  for (i = 0; i < mHackedGopCount; i++) {
    GOP                               = mHackedGops[i].GOP;
    Mode                              = GOP->Mode;
    Mode->Info->HorizontalResolution  = Width;
    Mode->Info->VerticalResolution    = Height;
    Mode->Info->PixelsPerScanLine     = PixelsPerScanLine;
    Mode->FrameBufferBase             = GetImageBase (Width, Height);
    Mode->FrameBufferSize             = ImageSize;

    mHackedGops[i].QueryMode          = GOP->QueryMode;
    GOP->QueryMode                    = QueryModeHack;
  }
  PrintDebug (L"Current mode is reported as %ux%u by %u GOP instance(s)\n", Width, Height, mHackedGopCount);
}


/**
  Returns the address an image has to be placed at to be in the center of the
  screen. It is not offset in directions in which the screen is smaller than
  the image.

  @param[in] Width      Image width.
  @param[in] Height     Image height.

**/
EFI_PHYSICAL_ADDRESS
GetImageBase (
  IN UINT32  Width,
  IN UINT32  Height
  )
{
  UINT32  OffsetX = 0;
  UINT32  OffsetY = 0;

  if (mDisplayInfo.HorizontalResolution > Width) {
    OffsetX = (mDisplayInfo.HorizontalResolution - Width) / 2;
  }
  if (mDisplayInfo.VerticalResolution > Height) {
    OffsetY = (mDisplayInfo.VerticalResolution - Height) / 2;
  }

  return mDisplayInfo.FrameBufferBase + ((UINT64)mDisplayInfo.PixelsPerScanLine * OffsetY + OffsetX) * 4;
}


/**
  Prints important information about the currently running and all available
  video modes.

**/
VOID
PrintVideoInfo (
  VOID
  )
{
  UINT32                                i;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *ModeInfo;
  UINTN                                 SizeOfInfo;

  PrintDebug (L"Current mode:\n");
  PrintDebug (L"  HorizontalResolution = %u\n", mDisplayInfo.HorizontalResolution);
  PrintDebug (L"  VerticalResolution = %u\n", mDisplayInfo.VerticalResolution);
  PrintDebug (L"  PixelFormat = %u\n", mDisplayInfo.PixelFormat);
  PrintDebug (L"  PixelsPerScanLine = %u\n", mDisplayInfo.PixelsPerScanLine);
  PrintDebug (L"  FrameBufferBase = %lx\n", mDisplayInfo.FrameBufferBase);
  PrintDebug (L"  FrameBufferSize = %u\n", mDisplayInfo.FrameBufferSize);

  PrintDebug (L"Available modes (MaxMode = %u):\n", mDisplayInfo.GOP->Mode->MaxMode);
  for (i = 0; i < mDisplayInfo.GOP->Mode->MaxMode; i++) {
    if (!EFI_ERROR (mDisplayInfo.GOP->QueryMode (mDisplayInfo.GOP, i, &SizeOfInfo, &ModeInfo))) {
      PrintDebug (L"  Mode%u: %ux%u\n", i, ModeInfo->HorizontalResolution, ModeInfo->VerticalResolution);
    }
  }
}


/**
  Switches between text and graphics on firmwares that treat them separately,
  such as the one in older Macs.

  @param[in] NewMode      Mode to switch to.

**/
STATIC
VOID
SwitchToMode (
  IN  EFI_CONSOLE_CONTROL_SCREEN_MODE   NewMode
  )
{
  EFI_CONSOLE_CONTROL_SCREEN_MODE   CurrentMode;
  EFI_CONSOLE_CONTROL_PROTOCOL      *ConsoleControl;

  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiConsoleControlProtocolGuid, NULL, (VOID **)&ConsoleControl))
    && !EFI_ERROR (ConsoleControl->GetMode (ConsoleControl, &CurrentMode, NULL, NULL))
    && (CurrentMode != NewMode)
    )
  {
    ConsoleControl->SetMode (ConsoleControl, NewMode);
  }
}


VOID
SwitchToText (
  VOID
  )
{
  SwitchToMode (EfiConsoleControlScreenText);
}


/**
  Fills the whole screen with black.

**/
VOID
ClearScreen (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL   FillColor;

  ZeroMem (&FillColor, sizeof (FillColor));
  SwitchToMode (EfiConsoleControlScreenGraphics);
  mDisplayInfo.GOP->Blt (
                      mDisplayInfo.GOP,
                      &FillColor,
                      EfiBltVideoFill,
                      0, 0, 0, 0,
                      mDisplayInfo.HorizontalResolution, mDisplayInfo.VerticalResolution, 0
                      );
}
