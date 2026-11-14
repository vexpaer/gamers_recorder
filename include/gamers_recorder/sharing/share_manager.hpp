#pragma once

#include "gamers_recorder/storage/media_database.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace gamers_recorder {

struct LanPeerDevice {
    std::string device_id;
    std::string device_name;
    std::string ip_address;
    uint16_t port = 47890;
    bool is_windows_receiver = true;
    int64_t last_seen_ms = 0;
};

struct QrCodeMatrix {
    uint32_t dimension = 25;
    std::vector<uint8_t> modules;  // 1 = dark, 0 = light (dimension * dimension)
    std::string svg;
};

class ShareManager {
public:
    ShareManager(MediaDatabase& db, uint16_t lan_port = 47890);
    ~ShareManager();

    // Section 10: LAN HTTP Transfer Server & Peer Discovery
    bool start_lan_server();
    void stop_lan_server();
    bool is_lan_server_running() const { return lan_running_.load(); }
    uint16_t lan_port() const { return lan_port_; }

    void register_discovered_peer(const LanPeerDevice& peer);
    std::vector<LanPeerDevice> discover_lan_devices() const;

    // Creates a LAN share session with QR code pairing & mobile browser download page
    ShareRecord create_lan_share(int64_t clip_id, const std::string& target_device_name = "Mobile / LAN Browser");

    // Section 10: Ephemeral Cloud Share Links (User-initiated only, default 48h expiry)
    ShareRecord create_temporary_cloud_link(
        int64_t clip_id,
        uint32_t expiry_hours = 48,
        bool allow_download = true,
        const std::string& endpoint_base = "https://share.gamers-recorder.local");

    // Revoke a share link early or check if a share token is currently valid & downloadable
    bool revoke_share(const std::string& token);
    bool is_share_token_valid(const std::string& token, int64_t now_ms = 0) const;

    // Builds the HTML page served to mobile browsers visiting the LAN QR code link
    std::string render_lan_download_html(const std::string& token) const;

    // Generates a 25x25 QR code matrix and SVG for Direct2D HUD/Modal & browser rendering
    static QrCodeMatrix generate_qr_code(const std::string& payload);

private:
    static std::string generate_random_token(size_t hex_len = 24);
    static std::string detect_local_lan_ip();
    void lan_http_loop();

    MediaDatabase& db_;
    uint16_t lan_port_ = 47890;
    std::atomic<bool> lan_running_{false};
    std::thread lan_thread_;
    mutable std::mutex peers_mutex_;
    std::vector<LanPeerDevice> peers_;
};

}  // namespace gamers_recorder
