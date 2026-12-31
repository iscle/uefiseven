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

#ifndef __DISPLAY_H
#define __DISPLAY_H

#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>

typedef struct {
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *GOP;                   // NULL if there is no display adapter

  // Real parameters of the screen, not affected by ForceVideoModeHack
  UINT32                        HorizontalResolution;
  UINT32                        VerticalResolution;
  EFI_GRAPHICS_PIXEL_FORMAT     PixelFormat;
  UINT32                        PixelsPerScanLine;
  EFI_PHYSICAL_ADDRESS          FrameBufferBase;
  UINTN                         FrameBufferSize;
} DISPLAY_INFO;

extern DISPLAY_INFO  mDisplayInfo;

EFI_STATUS
InitializeDisplay (
  VOID
  );

EFI_STATUS
SwitchVideoMode (
  IN UINT32  Width,
  IN UINT32  Height
  );

VOID
ForceVideoModeHack (
  IN UINT32  Width,
  IN UINT32  Height
  );

EFI_PHYSICAL_ADDRESS
GetImageBase (
  IN UINT32  Width,
  IN UINT32  Height
  );

VOID
PrintVideoInfo (
  VOID
  );

VOID
ClearScreen (
  VOID
  );

VOID
SwitchToText (
  VOID
  );

#endif
