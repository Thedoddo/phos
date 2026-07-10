#include <kernel.h>
#include <limine.h>

__attribute__((used, section(".requests")))
static volatile uint64_t base_revision[3] = LIMINE_BASE_REVISION(1);

__attribute__((used, section(".requests")))
volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".requests")))
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0
};

e820_entry_t e820_map[128];
uint32_t e820_count = 0;

extern void kernel_main(uint32_t count, e820_entry_t *map);

void _start(void) {
    if (LIMINE_BASE_REVISION_SUPPORTED(base_revision) == 0) {
        cpu_halt();
    }

    struct limine_memmap_response *memmap_response = memmap_request.response;
    if (memmap_response != NULL) {
        for (uint64_t i = 0; i < memmap_response->entry_count && i < 128; i++) {
            struct limine_memmap_entry *entry = memmap_response->entries[i];
            e820_map[i].base = entry->base;
            e820_map[i].length = entry->length;
            
            switch (entry->type) {
                case LIMINE_MEMMAP_USABLE:
                case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
                    e820_map[i].type = E820_USABLE;
                    break;
                case LIMINE_MEMMAP_ACPI_RECLAIMABLE:
                    e820_map[i].type = 3; /* ACPI Reclaim */
                    break;
                case LIMINE_MEMMAP_ACPI_NVS:
                    e820_map[i].type = 4; /* ACPI NVS */
                    break;
                default:
                    e820_map[i].type = E820_RESERVED;
                    break;
            }
            e820_count++;
        }
    }

    kernel_main(e820_count, e820_map);
    cpu_halt();
}
