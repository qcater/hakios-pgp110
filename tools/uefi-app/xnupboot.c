#include <efi.h>
#include <efilib.h>

#define PAYLOAD_BASE      0xF0000000ULL
#define PAYLOAD_MAGIC     0x50554E58u
#define PAYLOAD_MAX_SIZE  0x04000000u

typedef struct { UINT32 magic; UINT32 size; } payload_header;
typedef struct { char name[16]; UINT32 size; UINT32 reserved; } payload_entry;

static UINTN str_len16(const char *a, UINTN n)
{
    UINTN i = 0;
    while (i < n && a[i]) i++;
    return i;
}

static int name_is(const char *e, const char *want)
{
    UINTN a = str_len16(e, 16), b = str_len16(want, 64);
    return a == b && CompareMem(e, want, a) == 0;
}

EFI_STATUS efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st)
{
    InitializeLib(image, st);
    payload_header *ph = (payload_header *)(UINTN)PAYLOAD_BASE;

    Print(L"[xnupboot] payload magic %08x at %lx\n", ph->magic, (UINT64)PAYLOAD_BASE);
    if (ph->magic != PAYLOAD_MAGIC) {
        Print(L"[xnupboot] no XNUP payload, stop\n");
        return EFI_NOT_FOUND;
    }
    if (ph->size > PAYLOAD_MAX_SIZE - sizeof(*ph)) {
        Print(L"[xnupboot] payload size %x too big\n", ph->size);
        return EFI_INVALID_PARAMETER;
    }

    UINT8 *p = (UINT8 *)(ph + 1);
    UINT8 *end = p + ph->size;
    while (p + sizeof(payload_entry) <= end) {
        payload_entry *e = (payload_entry *)p;
        if (e->name[0] == 0) break;
        UINT8 *data = p + sizeof(*e);
        if ((UINT64)e->size > (UINT64)(end - data)) {
            Print(L"[xnupboot] entry too big\n");
            return EFI_INVALID_PARAMETER;
        }
        char nm[17];
        CopyMem(nm, e->name, 16); nm[16] = 0;
        Print(L"[xnupboot] entry '%a' size %x\n", nm, e->size);
        if (name_is(e->name, "loader.efi")) {
            VOID *buf = AllocatePool(e->size);
            if (!buf) return EFI_OUT_OF_RESOURCES;
            CopyMem(buf, data, e->size);
            EFI_HANDLE h = NULL;
            EFI_STATUS s = uefi_call_wrapper(BS->LoadImage, 6, FALSE, image, NULL, buf, e->size, &h);
            Print(L"[xnupboot] LoadImage: %r\n", s);
            if (EFI_ERROR(s)) return s;
            s = uefi_call_wrapper(BS->StartImage, 3, h, NULL, NULL);
            Print(L"[xnupboot] loader returned: %r\n", s);
            return s;
        }
        p = data + e->size;
        p += (16 - ((UINTN)p % 16)) % 16;
    }
    Print(L"[xnupboot] no loader.efi entry\n");
    return EFI_NOT_FOUND;
}
