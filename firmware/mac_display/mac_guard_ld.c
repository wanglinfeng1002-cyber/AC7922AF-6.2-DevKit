/* Keep the SDK's boot_info and update mailbox intact. Take one cache line
 * out of the Mac display's own SRAM heap. This memory is outside .ram0_bss
 * and .ram0_data, so C startup does not initialise it on warm reset. */
#define _RAM_HEAP_END __sdk_heap_end
#define RAM_HEAP_END __sdk_public_heap_end
#define _RAM_MALLOC_SIZE __sdk_heap_size
#define RAM_MALLOC_SIZE __sdk_public_heap_size
#include "../../sdk/cpu/wl83/sdk_ld.c"
#undef _RAM_HEAP_END
#undef RAM_HEAP_END
#undef _RAM_MALLOC_SIZE
#undef RAM_MALLOC_SIZE

_RAM_HEAP_END = (__sdk_heap_end - 32) / 32 * 32;
PROVIDE(RAM_HEAP_END = _RAM_HEAP_END);
_RAM_MALLOC_SIZE = _RAM_HEAP_END - _RAM_HEAP_BEGIN;
PROVIDE(RAM_MALLOC_SIZE = _RAM_MALLOC_SIZE);
__md_boot_guard = _RAM_HEAP_END;
ASSERT(_RAM_HEAP_END > _RAM_HEAP_BEGIN, "Mac display SRAM heap exhausted")
ASSERT(__md_boot_guard + 32 <= ORIGIN(boot_info), "Mac boot guard overlaps boot_info")
ASSERT(__md_boot_guard + 32 <= UPDATA_BEG, "Mac boot guard overlaps update memory")
