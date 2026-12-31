#include "model/equipment.h"

#include <cmath>
#include <set>

#include "core/log.h"

namespace sacred {
namespace {

bool same_name(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    // ASCII only, as tolower of the C locale: bone names are looked up for every worn part of every frame.
    const auto low = [](char ch) { return ch >= 'A' && ch <= 'Z' ? char(ch + ('a' - 'A')) : ch; };
    for (size_t i = 0; i < a.size(); ++i)
        if (low(a[i]) != low(b[i])) return false;
    return true;
}

Mat34 translation_of(Vec3 t) {
    Mat34 r;
    r.m[3] = t.x;
    r.m[7] = t.y;
    r.m[11] = t.z;
    return r;
}

// Euler angles in degrees, applied around X, then Y, then Z in the model frame.
Mat34 model_rotation(Vec3 degrees) {
    const float to_radians = 3.14159265f / 180.f;
    return rotation_xyz({degrees.x * to_radians, degrees.y * to_radians, degrees.z * to_radians});
}

void scale_linear_part(Mat34& m, float scale) {
    if (scale == 1.0f) return;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) m.m[row * 4 + col] *= scale;
}

bool placed_at(const Vec3& shift, const Vec3& turn) {
    return shift.x != 0 || shift.y != 0 || shift.z != 0 || turn.x != 0 || turn.y != 0 || turn.z != 0;
}

// Jede Platzierung mit Modell-Versatz einmal ins Log (Steckdose auf Trägerknochen, dessen Ruhelage-Basis
// und die erreichte Lage in Modellachsen), damit man sie an einem echten Modell nachrechnen kann.
std::set<std::string> logged_mounts;

void log_mount(const std::string& socket_name, const std::string& host_name, const Mat34& host_rest, Vec3 socket_at,
               Vec3 host_at) {
    if (!logged_mounts.insert(socket_name + "@" + host_name).second) return;
    log_line("hung_world: %s on %s: host bind origin (%.1f, %.1f, %.1f), basis X (%.2f, %.2f, %.2f) "
             "Y (%.2f, %.2f, %.2f) Z (%.2f, %.2f, %.2f); socket at (%.1f, %.1f, %.1f), delta (%.1f, %.1f, %.1f)",
             socket_name.c_str(), host_name.c_str(), double(host_rest.m[3]), double(host_rest.m[7]),
             double(host_rest.m[11]), double(host_rest.m[0]), double(host_rest.m[4]), double(host_rest.m[8]),
             double(host_rest.m[1]), double(host_rest.m[5]), double(host_rest.m[9]), double(host_rest.m[2]),
             double(host_rest.m[6]), double(host_rest.m[10]), double(socket_at.x), double(socket_at.y),
             double(socket_at.z), double(socket_at.x - host_at.x), double(socket_at.y - host_at.y),
             double(socket_at.z - host_at.z));
}

}  // namespace

int find_bone(const std::vector<GrnBone>& skeleton, const std::string& name) {
    for (size_t i = 0; i < skeleton.size(); ++i)
        if (same_name(skeleton[i].name, name)) return int(i);
    return -1;
}

Mat34 strip_scale(const Mat34& m) {
    Mat34 r = m;
    for (int c = 0; c < 3; ++c) {
        const float len = std::sqrt(m.m[c] * m.m[c] + m.m[4 + c] * m.m[4 + c] + m.m[8 + c] * m.m[8 + c]);
        if (len < 1e-8f) continue;
        for (int row = 0; row < 3; ++row) r.m[row * 4 + c] = m.m[row * 4 + c] / len;
    }
    return r;
}

std::vector<Mat34> worn_world(const std::vector<GrnBone>& item_skeleton, const std::vector<GrnBone>& host_skeleton,
                              const std::vector<Mat34>& host_world) {
    std::vector<Mat34> out(item_skeleton.size());
    for (size_t i = 0; i < item_skeleton.size(); ++i) {
        const int h = find_bone(host_skeleton, item_skeleton[i].name);
        if (h >= 0 && size_t(h) < host_world.size()) {
            out[i] = host_world[size_t(h)];
        } else {
            const uint32_t p = item_skeleton[i].parent;
            out[i] = (p < i) ? out[p] : (host_world.empty() ? Mat34{} : host_world[0]);
        }
    }
    return out;
}

std::vector<Mat34> hung_world(const std::vector<GrnBone>& item_skeleton, const std::vector<Mat34>& item_bind,
                              const std::string& socket, const std::vector<GrnBone>& host_skeleton,
                              const std::vector<Mat34>& host_world, const std::string& host_bone,
                              const std::vector<Mat34>* host_bind, Vec3 model_shift, Vec3 model_turn, float scale) {
    const int hb = find_bone(host_skeleton, host_bone);
    if (hb < 0 || size_t(hb) >= host_world.size()) return {};
    int sb = socket.empty() ? -1 : find_bone(item_skeleton, socket);
    if (sb < 0) sb = find_bone(item_skeleton, "Weapon_bone01");  // Vorgängername von Bone_weapon_01 in den
    // Spieldaten (Instrumente der Gaukler): find_bone vergleicht ohne Groß-/Kleinschreibung
    if (sb < 0) sb = 0;  // Teil ohne Steckdose: an der Wurzel gehalten
    if (size_t(sb) >= item_bind.size()) return {};  // Teil ohne Bindematrizen: nichts zu hängen
    const Mat34 socket_bind = strip_scale(item_bind[size_t(sb)]);
    const Mat34 host_now = strip_scale(host_world[size_t(hb)]);
    Mat34 attach = host_now * inverse(socket_bind);
    if (host_bind && size_t(hb) < host_bind->size() && placed_at(model_shift, model_turn)) {
        // The extra transform is expressed in model axes (x forward, y left, z up), while the host bone's
        // basis is twisted. Convert both the offset and the target orientation through the inverse bind
        // rotation so the socket sits at the bone origin plus model_shift with the requested model-space
        // orientation, regardless of the bone's local axes.
        const Mat34 host_rest = strip_scale((*host_bind)[size_t(hb)]);
        Mat34 rest_rot = host_rest;
        rest_rot.m[3] = rest_rot.m[7] = rest_rot.m[11] = 0;
        const Mat34 inv_rest = inverse(rest_rot);
        const Vec3 local_shift = inv_rest.transform_vector(model_shift);
        const Mat34 local_turn = inv_rest * model_rotation(model_turn) * rest_rot;
        attach = host_now * translation_of(local_shift) * local_turn * inverse(socket_bind);
        const Vec3 socket_at = attach.transform_point(
            Vec3{item_bind[size_t(sb)].m[3], item_bind[size_t(sb)].m[7], item_bind[size_t(sb)].m[11]});
        log_mount(item_skeleton[size_t(sb)].name, host_skeleton[size_t(hb)].name, host_rest, socket_at,
                  Vec3{host_world[size_t(hb)].m[3], host_world[size_t(hb)].m[7], host_world[size_t(hb)].m[11]});
    }
    std::vector<Mat34> out(item_bind.size());
    for (size_t i = 0; i < item_bind.size(); ++i) {
        out[i] = attach * item_bind[i];
        scale_linear_part(out[i], scale);
    }
    return out;
}

}  // namespace sacred
