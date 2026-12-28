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

#include "Filesystem.h"
#include "Util.h"

#include <Guid/FileInfo.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/FileHandleLib.h>


/**
  Creates a new path by replacing everything after the last separator.

  @param[in] FilePath     Path that will be the base for the new one.
  @param[in] Separator    '.' to replace file extension,
                          '\' to replace the whole file name.
  @param[in] NewEnding    What to put after the separator.

  @return                 New path to be released with FreePool or NULL
                          if there is no separator or not enough memory.

**/
CHAR16 *
ReplacePathEnding (
  IN  CONST CHAR16  *FilePath,
  IN  CHAR16        Separator,
  IN  CONST CHAR16  *NewEnding
  )
{
  UINTN   Length;
  CHAR16  *NewFilePath;

  for (Length = StrLen (FilePath); (Length > 0) && (FilePath[Length - 1] != Separator); Length--) {
  }
  if (Length == 0) {
    return NULL;
  }

  NewFilePath = AllocatePool (Length * sizeof (CHAR16) + StrSize (NewEnding));
  if (NewFilePath != NULL) {
    CopyMem (NewFilePath, FilePath, Length * sizeof (CHAR16));
    CopyMem (NewFilePath + Length, NewEnding, StrSize (NewEnding));
  }

  return NewFilePath;
}


/**
  Opens a file, which can not be a directory.

  @param[in] VolumeRoot   Volume the file resides on.
  @param[in] FilePath     Path to the file.
  @param[in] OpenMode     Combination of EFI_FILE_MODE_* values.

  @return                 File handle or NULL if it could not be opened.

**/
EFI_FILE_HANDLE
FileOpen (
  IN  EFI_FILE_HANDLE   VolumeRoot,
  IN  CHAR16            *FilePath,
  IN  UINT64            OpenMode
  )
{
  EFI_STATUS        Status;
  EFI_FILE_HANDLE   File;

  if ((VolumeRoot == NULL) || (FilePath == NULL)) {
    return NULL;
  }

  Status = VolumeRoot->Open (VolumeRoot, &File, FilePath, OpenMode, 0);
  if (!EFI_ERROR (Status) && (FileHandleIsDirectory (File) == EFI_SUCCESS)) {
    File->Close (File);
    Status = EFI_UNSUPPORTED;
  }
  PrintDebug (L"Opening file '%s': %r\n", FilePath, Status);

  return EFI_ERROR (Status) ? NULL : File;
}


BOOLEAN
FileExists (
  IN  EFI_FILE_HANDLE   VolumeRoot,
  IN  CHAR16            *FilePath
  )
{
  EFI_FILE_HANDLE   File;

  File = FileOpen (VolumeRoot, FilePath, EFI_FILE_MODE_READ);
  if (File == NULL) {
    return FALSE;
  }
  File->Close (File);

  return TRUE;
}


/**
  Reads a whole text file.

  @param[in] VolumeRoot   Volume the file resides on.
  @param[in] FilePath     Path to the file.

  @return                 Zero terminated contents to be released with FreePool
                          or NULL if the file could not be read.

**/
CHAR8 *
FileReadText (
  IN  EFI_FILE_HANDLE   VolumeRoot,
  IN  CHAR16            *FilePath
  )
{
  EFI_FILE_HANDLE   File;
  UINT64            FileSize;
  UINTN             Size;
  CHAR8             *Text = NULL;

  File = FileOpen (VolumeRoot, FilePath, EFI_FILE_MODE_READ);
  if (File == NULL) {
    return NULL;
  }

  if (!EFI_ERROR (FileHandleGetSize (File, &FileSize)) && (FileSize < SIZE_1MB)) {
    Size = (UINTN)FileSize;
    Text = AllocateZeroPool (Size + 1);
    if ((Text != NULL) && EFI_ERROR (File->Read (File, &Size, Text))) {
      FreePool (Text);
      Text = NULL;
    }
  }
  File->Close (File);

  return Text;
}
