#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace layertime {
namespace tdongle_c5 {

class WifiEnvironment {
public:
    struct AccessPoint {
        uint8_t bssid[6] = {};
        char ssid[33] = {};
    };

    // Runs immediately before classification on the same Wi-Fi task.
    void observe(const uint8_t *frame, uint16_t length)
    {
        _targetBssid = nullptr;
        _receiver = nullptr;
        if (length < 24 || (frame[0] & 3) != 0) return;
        const uint8_t type = frame[0] & 0x0c;
        const uint8_t subtype = frame[0] >> 4;
        if (type == 8) {
            // Infrastructure data uses the receiver toward the DS and the
            // transmitter from the DS. Four-address frames have no BSSID.
            switch (frame[1] & 3) {
            case 0: _targetBssid = frame + 16; break;
            case 1: _targetBssid = frame + 4; break;
            case 2: _targetBssid = frame + 10; break;
            }
            return;
        }
        if (type != 0) return;
        if (subtype == 10 || subtype == 12) {
            _receiver = frame + 4;
            return;
        }
        if ((subtype != 8 && subtype != 5) || length < 38) return;
        const uint8_t *bssid = frame + 16;
        if (!isBssid(bssid)) return;
        // Infrastructure beacons and probe responses carry the ESS capability.
        if ((frame[34] & 0x01) == 0) return;

        char ssid[33] = {};
        for (uint16_t offset = 36; offset + 2 <= length;) {
            const uint8_t id = frame[offset++];
            const uint8_t size = frame[offset++];
            if (size > length - offset) return;
            if (id == 0) {
                if (size > 32) return;
                bool hidden = true;
                for (uint8_t i = 0; i < size; ++i) {
                    const uint8_t c = frame[offset + i];
                    if (c != 0) hidden = false;
                    ssid[i] = (c < 32 || c == 127) ? '?' : static_cast<char>(c);
                }
                if (hidden) ssid[0] = '\0';
                break;
            }
            offset += size;
        }

        if (ssid[0] == '\0') return;
        Entry *slot = &_entries[0];
        for (Entry &entry : _entries) {
            if (entry.used && memcmp(entry.ap.bssid, bssid, 6) == 0) {
                slot = &entry;
                break;
            }
            if (!entry.used || (slot->used && _sequence - entry.seen > _sequence - slot->seen))
                slot = &entry;
        }
        slot->seen = ++_sequence;
        slot->used = true;
        memcpy(slot->ap.bssid, bssid, sizeof(slot->ap.bssid));
        memcpy(slot->ap.ssid, ssid, sizeof(slot->ap.ssid));
    }

    // Called synchronously during classification, while the frame is valid.
    AccessPoint frameTarget() const
    {
        AccessPoint ap;
        if (!_targetBssid || !isBssid(_targetBssid)) return ap;
        for (const Entry &entry : _entries) {
            if (entry.used && memcmp(entry.ap.bssid, _targetBssid, 6) == 0) return entry.ap;
        }
        memcpy(ap.bssid, _targetBssid, sizeof(ap.bssid));
        return ap;
    }

    // For deauth/disassoc, Address 1 is the addressed recipient. It may
    // be a station or broadcast, so an AP name requires an actual cache hit.
    void formatReceiver(char *out, size_t size) const
    {
        if (!_receiver) {
            snprintf(out, size, "Unavailable");
            return;
        }
        for (const Entry &entry : _entries) {
            if (entry.used && memcmp(entry.ap.bssid, _receiver, 6) == 0) {
                formatTarget(entry.ap, out, size);
                return;
            }
        }
        snprintf(out, size, "%02X:%02X:%02X:%02X:%02X:%02X",
                 _receiver[0], _receiver[1], _receiver[2], _receiver[3], _receiver[4], _receiver[5]);
    }

    // Publish and read under Hunter's event lock. The Wi-Fi task never writes USB.
    void publishTarget(const char *label, bool eapol)
    {
        _pendingEapol = eapol;
        snprintf(_pendingLabel, sizeof(_pendingLabel), "%s", label);
    }

    bool takeTarget(char (&label)[54], bool &eapol)
    {
        if (!_pendingLabel[0]) return false;
        eapol = _pendingEapol;
        memcpy(label, _pendingLabel, sizeof(_pendingLabel));
        _pendingLabel[0] = '\0';
        return true;
    }

    static void formatTarget(const AccessPoint &ap, char *out, size_t size)
    {
        if (!isBssid(ap.bssid)) {
            snprintf(out, size, "unknown AP");
            return;
        }
        snprintf(out, size, "%s [%02X:%02X:%02X:%02X:%02X:%02X]",
                 ap.ssid[0] ? ap.ssid : "unknown SSID",
                 ap.bssid[0], ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5]);
    }

private:
    static bool isBssid(const uint8_t *mac)
    {
        const uint8_t zero[6] = {};
        return (mac[0] & 1) == 0 && memcmp(mac, zero, sizeof(zero)) != 0;
    }

    struct Entry {
        AccessPoint ap;
        uint32_t seen = 0;
        bool used = false;
    };

    Entry _entries[64] = {};
    uint32_t _sequence = 0;
    const uint8_t *_targetBssid = nullptr;
    const uint8_t *_receiver = nullptr;
    bool _pendingEapol = false;
    char _pendingLabel[54] = {};
};

} // namespace tdongle_c5
} // namespace layertime
