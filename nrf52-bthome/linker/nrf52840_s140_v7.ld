/* nRF52840 with SoftDevice S140 7.x (as shipped on the Seeed XIAO nRF52840's
 * Adafruit UF2 bootloader): the application starts at 0x27000. It ends at
 * 0xED000, where the Adafruit core's InternalFS (LittleFS) begins. */

SEARCH_DIR(.)
GROUP(-lgcc -lc -lnosys)

MEMORY
{
  FLASH (rx)     : ORIGIN = 0x27000, LENGTH = 0xED000 - 0x27000

  /* SRAM used by the SoftDevice depends on the Bluefruit configuration;
   * 0x20006000 is what the Adafruit core's own linker scripts reserve. */
  RAM (rwx) :  ORIGIN = 0x20006000, LENGTH = 0x20040000 - 0x20006000
}

SECTIONS
{
  . = ALIGN(4);
  .svc_data :
  {
    PROVIDE(__start_svc_data = .);
    KEEP(*(.svc_data))
    PROVIDE(__stop_svc_data = .);
  } > RAM

  .fs_data :
  {
    PROVIDE(__start_fs_data = .);
    KEEP(*(.fs_data))
    PROVIDE(__stop_fs_data = .);
  } > RAM
} INSERT AFTER .data;

INCLUDE "nrf52_common.ld"
