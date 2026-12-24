// Some DevKits carry an XMC XM25QH128A flash (ID 20 7018). ESP-IDF 6.1.1 doesn't list it and restarts forever.
#include "esp_err.h"
#include "esp_rom_spiflash.h"

esp_err_t __real_bootloader_flash_xmc_startup(void);

esp_err_t __wrap_bootloader_flash_xmc_startup(void)
{
    // ESP-IDF's recovery runs first and reads the ID again: a listed chip that started badly still gets fixed.
    esp_err_t err = __real_bootloader_flash_xmc_startup();
    return err != ESP_OK && g_rom_flashchip.device_id == 0x207018 ? ESP_OK : err;
}
