/** @file
  Start the HakiOS loader from the XNUP payload the boot shim placed in RAM.

  loader.efi reads the payload at PAYLOAD_BASE (0xF0000000, see
  arch/arm64/boot/src/conventions.h). This application parses the same
  container, finds the entry named "loader.efi", and starts it.
**/
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/DebugLib.h>
#include <Protocol/LoadedImage.h>

STATIC VOID
Say (
  IN CONST CHAR16  *Fmt,
  ...
  )
{
  VA_LIST  Args;
  CHAR16   Line[160];

  VA_START (Args, Fmt);
  UnicodeVSPrint (Line, sizeof (Line), Fmt, Args);
  VA_END (Args);
  if (gST != NULL && gST->ConOut != NULL) {
    gST->ConOut->OutputString (gST->ConOut, Line);
    gST->ConOut->OutputString (gST->ConOut, L"\r\n");
  }
}

#define PAYLOAD_BASE     0xF0000000ULL
#define PAYLOAD_MAGIC    0x50554E58u   /* "XNUP" */
#define PAYLOAD_MAX      0x04000000u

typedef struct { UINT32 Magic; UINT32 Size; } PAYLOAD_HEADER;
typedef struct { CHAR8 Name[16]; UINT32 Size; UINT32 Reserved; } PAYLOAD_ENTRY;

STATIC BOOLEAN
NameIs (
  IN CONST CHAR8  *Name,
  IN CONST CHAR8  *Want
  )
{
  UINTN A = 0, B = 0;

  while (A < 16 && Name[A] != 0) A++;
  while (Want[B] != 0) B++;
  return (BOOLEAN)(A == B && CompareMem (Name, Want, A) == 0);
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  // 最早期盲刷屏：不依赖任何驱动。看到条纹就说明本应用执行了
  {
    volatile UINT32 *fb = (volatile UINT32 *)(UINTN)0xB8000000ULL;
    for (UINTN i = 0; i < (1920u * 1080u); i += 4) {
      fb[i] = ((i / 4) & 1) ? 0x00FF00FFu : 0x0000FFFFu;
    }
    for (UINTN i = 0; i < 1920u * 8u; i++) {
      fb[i] = 0x00FFFFFFu;
    }
  }

  STATIC CONST UINT64  Candidates[] = { PAYLOAD_BASE, 0x10308070ULL, 0xF0000000ULL, 0xA7700000ULL };
  PAYLOAD_HEADER       *Header = NULL;
  UINT8                *P, *End;
  CHAR8                 Name[17];
  UINTN                 I;

  // 不同固件把 payload 放在不同地址：逐个看，取魔数对得上的那个
  for (I = 0; I < ARRAY_SIZE (Candidates); I++) {
    PAYLOAD_HEADER  *H = (PAYLOAD_HEADER *)(UINTN)Candidates[I];
    Say (L"XnupBoot: magic %08x at %lx", (UINT32)H->Magic, Candidates[I]);
    DEBUG ((DEBUG_ERROR, "XnupBoot: magic %08x at %lx\n", H->Magic, Candidates[I]));
    if (H->Magic == PAYLOAD_MAGIC) {
      Header = H;
      break;
    }
  }
  if (Header == NULL) {
    Say (L"XnupBoot: no XNUP payload found");
    DEBUG ((DEBUG_ERROR, "XnupBoot: no XNUP payload found\n"));
    return EFI_NOT_FOUND;
  }
  if (Header->Size > PAYLOAD_MAX - sizeof (*Header)) {
    return EFI_INVALID_PARAMETER;
  }

  P   = (UINT8 *)(Header + 1);
  End = P + Header->Size;
  while (P + sizeof (PAYLOAD_ENTRY) <= End) {
    PAYLOAD_ENTRY  *Entry = (PAYLOAD_ENTRY *)P;
    UINT8          *Data  = P + sizeof (*Entry);

    if (Entry->Name[0] == 0) {
      break;
    }
    if ((UINT64)Entry->Size > (UINT64)(End - Data)) {
      return EFI_INVALID_PARAMETER;
    }
    CopyMem (Name, Entry->Name, 16);
    Name[16] = 0;
    DEBUG ((DEBUG_ERROR, "XnupBoot: entry '%a' size %x\n", Name, Entry->Size));
    if (NameIs (Entry->Name, "loader.efi")) {
      VOID        *Buffer;
      EFI_HANDLE  Loaded = NULL;
      EFI_STATUS  Status;

      Buffer = AllocatePool (Entry->Size);
      if (Buffer == NULL) {
        return EFI_OUT_OF_RESOURCES;
      }
      CopyMem (Buffer, Data, Entry->Size);
      Status = gBS->LoadImage (FALSE, ImageHandle, NULL, Buffer, Entry->Size, &Loaded);
      DEBUG ((DEBUG_ERROR, "XnupBoot: LoadImage %r\n", Status));
      if (EFI_ERROR (Status)) {
        FreePool (Buffer);
        return Status;
      }
      Status = gBS->StartImage (Loaded, NULL, NULL);
      DEBUG ((DEBUG_ERROR, "XnupBoot: loader returned %r\n", Status));
      return Status;
    }
    P = Data + Entry->Size;
    P += (16 - ((UINTN)P % 16)) % 16;
  }

  DEBUG ((DEBUG_ERROR, "XnupBoot: no loader.efi entry\n"));
  return EFI_NOT_FOUND;
}
