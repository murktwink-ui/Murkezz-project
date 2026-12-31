#include "model/equipment.h"

#include <cmath>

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

// Drehung um die Querachse y (links) der Modellachsen, Grad: x' = c*x + s*z, z' = -s*x + c*z.
Mat34 turn_y(float degrees) {
    const float a = degrees * 3.14159265f / 180.f;
    const float c = std::cos(a), s = std::sin(a);
    Mat34 r;
    r.m[0] = c;
    r.m[2] = s;
    r.m[8] = -s;
    r.m[10] = c;
    return r;
}

bool placed_at(const Vec3& shift, float turn) {
    return shift.x != 0 || shift.y != 0 || shift.z != 0 || turn != 0;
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
                              const std::vector<Mat34>* host_bind, Vec3 model_shift, float model_turn) {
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
        // Zusatz im Modellrahmen der Ruhelage: um den Knochenursprung drehen und verschieben, dann mit der
        // Pose des Trägers mitführen. In der Ruhelage sitzt die Steckdose danach am Ursprung des
        // Trägerknochens plus model_shift, gleich welche Basis der Knochen hat.
        const Mat34 host_rest = strip_scale((*host_bind)[size_t(hb)]);
        const Vec3 origin{host_rest.m[3], host_rest.m[7], host_rest.m[11]};
        const Mat34 shift =
            translation_of(origin + model_shift) * turn_y(model_turn) * translation_of(origin * -1.f);
        attach = host_now * inverse(host_rest) * shift * host_rest * inverse(socket_bind);
    }
    std::vector<Mat34> out(item_bind.size());
    for (size_t i = 0; i < item_bind.size(); ++i) out[i] = attach * item_bind[i];
    return out;
}

}  // namespace sacred
