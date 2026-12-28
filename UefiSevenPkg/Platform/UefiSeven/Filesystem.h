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

#ifndef __FILESYSTEM_H
#define __FILESYSTEM_H

#include <Uefi.h>
#include <Protocol/SimpleFileSystem.h>

CHAR16 *
ReplacePathEnding (
  IN  CONST CHAR16  *FilePath,
  IN  CHAR16        Separator,
  IN  CONST CHAR16  *NewEnding
  );

EFI_FILE_HANDLE
FileOpen (
  IN  EFI_FILE_HANDLE   VolumeRoot,
  IN  CHAR16            *FilePath,
  IN  UINT64            OpenMode
  );

BOOLEAN
FileExists (
  IN  EFI_FILE_HANDLE   VolumeRoot,
  IN  CHAR16            *FilePath
  );

CHAR8 *
FileReadText (
  IN  EFI_FILE_HANDLE   VolumeRoot,
  IN  CHAR16            *FilePath
  );

#endif
