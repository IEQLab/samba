#pragma once

#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/automation.h"
#include <atomic>
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

namespace esphome {
namespace sd_spi_card {

class SdSpiCardMountTrigger;  // Forward declaration

enum class WriteResult {
  SUCCESS,
  NOT_MOUNTED,
  FILE_ERROR,
  WRITE_ERROR
};

// ERASED: card-level erase then format; FORMATTED: the card refused the erase, so only the
// filesystem was rebuilt and the old sectors may still be readable
enum class EraseState : uint8_t { IDLE, ERASING, ERASED, FORMATTED, FAILED };

class SdSpiCard : public Component {
public:
  void setup() override;
  void dump_config() override;
  void loop() override;
  float get_setup_priority() const override { return setup_priority::IO; }
  
  bool is_mounted() const { return mounted_; }
  void dump_info();
  
  // Check if card is still present and remount if needed
  bool check_and_remount();
  
  void set_pins(int clk, int mosi, int miso, int cs) {
    clk_pin_ = (gpio_num_t)clk;
    mosi_pin_ = (gpio_num_t)mosi;
    miso_pin_ = (gpio_num_t)miso;
    cs_pin_   = (gpio_num_t)cs;
  }
  
  void set_mount_point(const std::string &path) { mount_point_ = path; }
  
  void set_auto_mount(bool auto_mount) { auto_mount_ = auto_mount; }
  
  // Register mount trigger
  void add_on_mount_callback(std::function<void()> &&callback) {
    this->mount_callback_.add(std::move(callback));
  }
  
  // Manually mount the card
  bool mount();
  
  // Improved file helpers with error reporting
  WriteResult write_file(const std::string &path, const std::vector<uint8_t> &data);
  WriteResult append_file(const std::string &path, const std::vector<uint8_t> &data);
  WriteResult create_file(const std::string &path, const std::vector<uint8_t> &data);
  
  // Check if file exists
  bool file_exists(const std::string &path);
  
  // Ensure data is flushed to card
  void sync();

  // Erase the whole card and format it FAT32 on a background task; false if unmounted or busy.
  // The card reads unmounted until it is done, then on_mount fires again.
  bool erase_card();
  EraseState erase_state() const { return erase_state_; }
  
protected:
  bool mount_card_();
  void unmount_card_();
  esp_err_t mount_fs_(bool format);
  static void erase_task_(void *arg);
  void finish_erase_();
  
private:
  std::atomic<bool> mounted_{false};  // also read by sd_file_server's httpd task
  bool auto_mount_{true};
  std::string mount_point_{"/sd"};
  sdmmc_card_t *card_{nullptr};
  
  uint32_t last_check_millis_{0};
  uint32_t check_interval_ms_{300000};  // Check card every 5 minutes
  uint32_t remount_retry_interval_ms_{30000};  // Retry remount every 30 seconds after ejection
  uint32_t failed_writes_{0};
  static constexpr uint32_t MAX_FAILED_WRITES = 2;
  
  gpio_num_t clk_pin_{GPIO_NUM_NC};
  gpio_num_t mosi_pin_{GPIO_NUM_NC};
  gpio_num_t miso_pin_{GPIO_NUM_NC};
  gpio_num_t cs_pin_{GPIO_NUM_NC};
  
  spi_host_device_t spi_host_{SPI2_HOST};  // HSPI on the ESP32; the HSPI_HOST alias is gone in ESP-IDF 6
  bool spi_initialized_{false};

  std::atomic<EraseState> erase_state_{EraseState::IDLE};
  std::atomic<bool> erase_done_{false};  // set by the erase task, consumed by loop()
  bool erase_ok_{false};
  esp_err_t erase_mount_err_{ESP_OK};
  
  CallbackManager<void()> mount_callback_;
};

}  // namespace sd_spi_card
}  // namespace esphome