/**
 * @file usb_ncm_netif.h
 * @brief TinyUSB CDC-NCM Ethernet emulation + lwIP esp_netif + DHCP server for ESP32-S3.
 *
 * Requires Arduino IDE settings for ESP32-S3:
 *   - USB Mode: "USB-OTG (TinyUSB)"
 *   - USB CDC On Boot: "Enabled" (optional, for composite USB serial debug)
 *
 * Exposes a standard USB CDC-NCM network adapter to Windows 10/11, macOS, and Linux
 * without requiring third-party drivers.
 */

#ifndef USB_NCM_NETIF_H
#define USB_NCM_NETIF_H

#include <Arduino.h>
#include <IPAddress.h>
#include "esp_netif.h"

class USBNcmNetif {
 public:
  /**
   * @brief Constructor registers the TinyUSB CDC-NCM interface before USB.begin().
   * Instantiate as a global object so it runs before app_main() starts TinyUSB.
   */
  USBNcmNetif();

  /**
   * @brief Initializes lwIP netif, assigns static IP, and starts the DHCP server.
   * @param local_ip Static IPv4 address of the ESP32-S3 USB Ethernet interface (e.g. 192.168.7.1).
   * @param subnet   Subnet mask (e.g. 255.255.255.0).
   * @return true on success.
   */
  bool begin(IPAddress local_ip = IPAddress(192, 168, 7, 1),
             IPAddress subnet = IPAddress(255, 255, 255, 0));

  /** @brief Returns true once USB-NCM is mounted and netif is active. */
  bool isLinkUp() const;

  /** @brief Returns the configured local IPv4 address. */
  IPAddress localIP() const { return _local_ip; }

  /** @brief Returns pointer to the 6-byte device MAC address. */
  const uint8_t* macAddress() const;

  /** @brief Returns underlying esp_netif handle. */
  esp_netif_t* netif() const { return _netif; }

 private:
  esp_netif_t* _netif = nullptr;
  IPAddress _local_ip;
  IPAddress _subnet;
};

#endif  // USB_NCM_NETIF_H
