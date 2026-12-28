/** @file
  Constants shared between C code and the Int10h handler assembly.
  Only preprocessor directives are allowed in here.
**/

#ifndef __INT10H_H
#define __INT10H_H

// The only video mode offered
#define VBE_MODE_NUMBER           0x00F1
#define VBE_MODE_LINEAR           0x4000

// VGA ROM layout: information blocks filled in by C code, then the handler
#define VBE_BLOCK_SIZE            256
#define VBE_INFO_OFFSET           0
#define VBE_MODE_INFO_OFFSET      256
#define INT10H_HANDLER_OFFSET     512

#endif
