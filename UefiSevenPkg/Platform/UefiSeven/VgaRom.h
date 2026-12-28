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

#ifndef __VGA_ROM_H
#define __VGA_ROM_H

#include <Uefi.h>

// The only resolution the Int10h handler offers, as expected by Windows 7
#define VESA_WIDTH    1024
#define VESA_HEIGHT   768

VOID
ClaimIvt (
  VOID
  );

BOOLEAN
IsInt10hHandlerDefined (
  VOID
  );

EFI_STATUS
InstallInt10hHandler (
  VOID
  );

#endif
