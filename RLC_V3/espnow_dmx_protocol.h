/**
 * @file espnow_dmx_protocol.h
 * @brief Shared ESP-NOW v2.0 packed DMX512 broadcast protocol for TaktLight <-> RLC_V3.
 *
 * Packs up to 2 full 512-byte DMX universes per ESP-NOW v2.0 broadcast frame
 * (max 1036 bytes <= ESP_NOW_MAX_DATA_LEN_V2 = 1470 bytes).
 *
 * Universe indexing is 0-based (matches Art-Net and RLC_V3):
 *   - Art-Net universe U  -> protocol universe U
 *   - sACN universe U>=1  -> protocol universe (U - 1)
 */

#ifndef ESPNOW_DMX_PROTOCOL_H
#define ESPNOW_DMX_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

#define ESPNOW_DMX_MAGIC_0           0x52  // 'R'
#define ESPNOW_DMX_MAGIC_1           0x4C  // 'L'
#define ESPNOW_DMX_PROTO_VERSION     0x02

#define ESPNOW_DMX_UNIVERSE_SIZE     512
#define ESPNOW_DMX_MAX_SLOTS         2

#define ESPNOW_DMX_DEFAULT_CHANNEL   6
#define ESPNOW_DMX_MIN_CHANNEL       1
#define ESPNOW_DMX_MAX_CHANNEL       13

#define ESPNOW_DMX_FLAG_SYNC         0x01  // Final packet of current frame burst -> latch LEDs
#define ESPNOW_DMX_FLAG_REDUNDANT    0x02  // Redundant retransmission of same frame_id

#pragma pack(push, 1)
typedef struct {
  uint8_t magic[2];        // 'R', 'L'
  uint8_t version;         // ESPNOW_DMX_PROTO_VERSION (2)
  uint8_t flags;           // ESPNOW_DMX_FLAG_*
  uint16_t frame_id;       // Monotonic frame counter (for deduplication)
  uint8_t slot_count;      // 1 or 2 universes in this packet
  uint8_t reserved;        // 0
  uint16_t universe[ESPNOW_DMX_MAX_SLOTS];  // 0-based universe IDs
} espnow_dmx_header_t;

typedef struct {
  espnow_dmx_header_t hdr;
  uint8_t data[ESPNOW_DMX_MAX_SLOTS][ESPNOW_DMX_UNIVERSE_SIZE];
} espnow_dmx_packet_t;
#pragma pack(pop)

static inline size_t espnow_dmx_packet_size(uint8_t slot_count) {
  return sizeof(espnow_dmx_header_t) + ((size_t)slot_count * ESPNOW_DMX_UNIVERSE_SIZE);
}

#endif  // ESPNOW_DMX_PROTOCOL_H
