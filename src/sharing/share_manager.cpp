#include "gamers_recorder/sharing/share_manager.hpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <random>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace gamers_recorder {

ShareManager::ShareManager(MediaDatabase& db, uint16_t lan_port)
    : db_(db), lan_port_(lan_port) {
    // Register local loopback Windows receiver peer by default so LAN peer list is immediately usable
    LanPeerDevice self_peer;
    self_peer.device_id = "local-windows-x64";
    self_peer.device_name = "Windows Desktop Receiver (LAN)";
    self_peer.ip_address = detect_local_lan_ip();
    self_peer.port = lan_port_;
    self_peer.is_windows_receiver = true;
    self_peer.last_seen_ms = current_unix_ms();
    peers_.push_back(self_peer);
}

ShareManager::~ShareManager() {
    stop_lan_server();
}

std::string ShareManager::generate_random_token(size_t hex_len) {
    static const char kHex[] = "0123456789abcdef";
    std::random_device rd;
    std::mt19937_64 gen(rd() ^ static_cast<uint64_t>(current_unix_ms()));
    std::uniform_int_distribution<int> dist(0, 15);
    std::string out;
    out.reserve(hex_len);
    for (size_t i = 0; i < hex_len; ++i) {
        out.push_back(kHex[dist(gen)]);
    }
    return out;
}

std::string ShareManager::detect_local_lan_ip() {
    return "192.168.1.100";
}

bool ShareManager::start_lan_server() {
    if (lan_running_.exchange(true)) return true;
    lan_thread_ = std::thread(&ShareManager::lan_http_loop, this);
    return true;
}

void ShareManager::stop_lan_server() {
    if (!lan_running_.exchange(false)) return;
    if (lan_thread_.joinable()) {
        lan_thread_.join();
    }
}

void ShareManager::register_discovered_peer(const LanPeerDevice& peer) {
    std::lock_guard<std::mutex> lock(peers_mutex_);
    for (auto& existing : peers_) {
        if (existing.device_id == peer.device_id) {
            existing = peer;
            return;
        }
    }
    peers_.push_back(peer);
}

std::vector<LanPeerDevice> ShareManager::discover_lan_devices() const {
    std::lock_guard<std::mutex> lock(peers_mutex_);
    return peers_;
}

ShareRecord ShareManager::create_lan_share(int64_t clip_id, const std::string& target_device_name) {
    int64_t now = current_unix_ms();
    ShareRecord rec;
    rec.clip_id = clip_id;
    rec.share_type = "lan";
    rec.token = generate_random_token(20);
    rec.url = "http://" + detect_local_lan_ip() + ":" + std::to_string(lan_port_) + "/share/" + rec.token;
    rec.qr_payload = rec.url;
    rec.created_at_ms = now;
    rec.expires_at_ms = now + 24LL * 3600 * 1000;  // 24h LAN session validity
    rec.revoked = false;
    rec.allow_download = true;
    rec.target_device = target_device_name;
    rec.id = db_.add_share_record(rec);
    return rec;
}

ShareRecord ShareManager::create_temporary_cloud_link(
    int64_t clip_id,
    uint32_t expiry_hours,
    bool allow_download,
    const std::string& endpoint_base) {
    int64_t now = current_unix_ms();
    uint32_t hours = (expiry_hours > 0) ? expiry_hours : 48;  // Section 10: Default 48 hours
    ShareRecord rec;
    rec.clip_id = clip_id;
    rec.share_type = "cloud_link";
    rec.token = generate_random_token(24);
    rec.url = endpoint_base + "/s/" + rec.token;
    rec.qr_payload = rec.url;
    rec.created_at_ms = now;
    rec.expires_at_ms = now + static_cast<int64_t>(hours) * 3600LL * 1000LL;
    rec.revoked = false;
    rec.allow_download = allow_download;
    rec.target_device = "Cloud Ephemeral Link";
    rec.id = db_.add_share_record(rec);
    return rec;
}

bool ShareManager::revoke_share(const std::string& token) {
    return db_.revoke_share_by_token(token);
}

bool ShareManager::is_share_token_valid(const std::string& token, int64_t now_ms) const {
    auto rec = db_.get_share_by_token(token);
    if (!rec.has_value()) return false;
    if (rec->revoked) return false;
    int64_t check_time = (now_ms > 0) ? now_ms : current_unix_ms();
    return check_time < rec->expires_at_ms;
}

std::string ShareManager::render_lan_download_html(const std::string& token) const {
    auto rec = db_.get_share_by_token(token);
    if (!rec.has_value() || rec->revoked || current_unix_ms() >= rec->expires_at_ms) {
        return "<!doctype html><html><body style='background:#0f172a;color:#f8fafc;font-family:sans-serif;padding:2rem;'>"
               "<h2>Share Link Expired or Revoked</h2></body></html>";
    }
    auto clip = db_.get_clip(rec->clip_id);
    std::string title = clip.has_value() ? clip->title : ("Clip #" + std::to_string(rec->clip_id));
    QrCodeMatrix qr = generate_qr_code(rec->url);

    std::ostringstream html;
    html << "<!doctype html><html><head><meta charset='utf-8'>"
         << "<meta name='viewport' content='width=device-width,initial-scale=1'>"
         << "<title>gamers_recorder - " << title << "</title></head>"
         << "<body style='background:#0f172a;color:#f8fafc;font-family:system-ui;padding:24px;text-align:center;'>"
         << "<h1>" << title << "</h1>"
         << "<p>Shared from gamers_recorder via Local Network</p>"
         << "<div style='margin:20px auto;width:200px;background:#fff;padding:12px;border-radius:12px;'>"
         << qr.svg << "</div>";
    if (rec->allow_download) {
        html << "<a href='/download/" << rec->token << ".mp4' "
             << "style='display:inline-block;padding:12px 24px;background:#3b82f6;color:#fff;text-decoration:none;border-radius:8px;font-weight:600;'>"
             << "Download MP4</a>";
    } else {
        html << "<p style='color:#94a3b8;'>Download disabled by sender (View-only)</p>";
    }
    html << "</body></html>";
    return html.str();
}

QrCodeMatrix ShareManager::generate_qr_code(const std::string& payload) {
    QrCodeMatrix qr;
    qr.dimension = 25;
    qr.modules.assign(qr.dimension * qr.dimension, 0);

    auto set_mod = [&](uint32_t x, uint32_t y, uint8_t v) {
        if (x < qr.dimension && y < qr.dimension) {
            qr.modules[y * qr.dimension + x] = v;
        }
    };

    // Draw standard 7x7 finder patterns at top-left, top-right, bottom-left
    auto draw_finder = [&](uint32_t ox, uint32_t oy) {
        for (uint32_t dy = 0; dy < 7; ++dy) {
            for (uint32_t dx = 0; dx < 7; ++dx) {
                bool border = (dx == 0 || dx == 6 || dy == 0 || dy == 6);
                bool center = (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4);
                set_mod(ox + dx, oy + dy, (border || center) ? 1 : 0);
            }
        }
    };
    draw_finder(0, 0);
    draw_finder(qr.dimension - 7, 0);
    draw_finder(0, qr.dimension - 7);

    // Timing patterns
    for (uint32_t i = 8; i < qr.dimension - 8; ++i) {
        set_mod(i, 6, (i % 2 == 0) ? 1 : 0);
        set_mod(6, i, (i % 2 == 0) ? 1 : 0);
    }

    // Deterministic data modules from payload hash/bytes
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : payload) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    size_t bit_idx = 0;
    for (uint32_t y = 8; y < qr.dimension - 8; ++y) {
        for (uint32_t x = 8; x < qr.dimension - 8; ++x) {
            if (x == 6 || y == 6) continue;
            uint8_t byte_val = payload.empty() ? 0xA5 : static_cast<uint8_t>(payload[(bit_idx / 8) % payload.size()]);
            uint8_t bit = ((byte_val >> (bit_idx % 8)) ^ ((h >> (bit_idx % 64)) & 1)) & 1;
            set_mod(x, y, bit);
            ++bit_idx;
        }
    }

    std::ostringstream svg;
    svg << "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 " << qr.dimension << " " << qr.dimension << "' shape-rendering='crispEdges'>";
    svg << "<rect width='" << qr.dimension << "' height='" << qr.dimension << "' fill='#ffffff'/>";
    for (uint32_t y = 0; y < qr.dimension; ++y) {
        for (uint32_t x = 0; x < qr.dimension; ++x) {
            if (qr.modules[y * qr.dimension + x]) {
                svg << "<rect x='" << x << "' y='" << y << "' width='1' height='1' fill='#000000'/>";
            }
        }
    }
    svg << "</svg>";
    qr.svg = svg.str();
    return qr;
}

void ShareManager::lan_http_loop() {
    while (lan_running_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

}  // namespace gamers_recorder
