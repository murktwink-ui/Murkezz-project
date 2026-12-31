#pragma once
// Zubehör an einem Träger: getragene Teile (Rüstung, Haar, Gürtel) und an Knochen gehängte (Waffen, Schilde,
// Flügel). Rechnet nur die Weltmatrizen des Zubehörs aus denen des Trägers; Skinning und Zeichnen macht
// ModelInstance::pose_from_world.
//
// Herkunft (OpenSacred docs/re/equipment.md, am Code der GOG-Exe 2.28 belegt, dort "Worn items", "The bones",
// "The choice of the hero's figures"):
//   - Getragen (Plätze 0 bis 7 und 14 bis 16, 0x401A70): das Modell des Teils samt Skelettkopie wird auf das
//     Skelett des Trägers gelegt (GrannyWearSequence, 0x44C980): jeder Knochen nimmt die Matrix des Trägerknochens
//     gleichen Namens. Der Träger zeichnet alle seine Netze trotzdem (kein Netz wird ausgeblendet).
//   - Gehängt (0x555300, 0x44C670): die Steckdose des Zubehörs (Knochen "Bone_weapon_01", "Bone_weapon_02",
//     "Bone_spine") wird auf einen Knochen des Trägers gelegt, Maske 0x3F: Lage und Drehung, nicht der Maßstab
//     (vermutet, OpenSacred: die Dunkelelfenklingen standen mit Maßstab viermal zu lang). Fehlt die Steckdose im
//     Modell, hält der Träger das Teil an seiner Wurzel (Knochen 0).
#include <string>
#include <vector>

#include "model/grn.h"
#include "model/math3d.h"

namespace sacred {

// Knochen mit diesem Namen (Groß-/Kleinschreibung egal), -1 wenn keiner.
int find_bone(const std::vector<GrnBone>& skeleton, const std::string& name);

// Matrix ohne Maßstab und Scherung: Achsen der 3x3-Matrix normiert, Verschiebung bleibt.
Mat34 strip_scale(const Mat34& m);

// Getragenes Teil: Weltmatrix je Knochen des Teils. Knochen ohne Namensgleichen im Träger nehmen die ihres
// Elternknochens (der Wurzel: die Wurzel des Trägers).
std::vector<Mat34> worn_world(const std::vector<GrnBone>& item_skeleton, const std::vector<GrnBone>& host_skeleton,
                              const std::vector<Mat34>& host_world);

// Hung part: socket is the part's socket name ("" or missing means the root), host_bone is the host bone.
// item_bind contains the part's bind-pose world matrices. With host_bind (the host's bind pose, or nullptr for
// none), model_shift/model_turn add a transform in the host's model axes (x forward, y left, z up) around the
// host bone origin. model_turn contains Euler angles in degrees, applied around X, then Y, then Z. The transform
// is converted through the bind pose into the bone frame because Biped bone bases are twisted against the model
// axes (for example X along the spine); a shift in bone axes would point in another direction. scale multiplies
// only the linear 3x3 part of each resulting item matrix, leaving its translation and the socket position intact.
// Returns the part's world matrices, or an empty vector if the host does not have the bone.
std::vector<Mat34> hung_world(const std::vector<GrnBone>& item_skeleton, const std::vector<Mat34>& item_bind,
                              const std::string& socket, const std::vector<GrnBone>& host_skeleton,
                              const std::vector<Mat34>& host_world, const std::string& host_bone,
                              const std::vector<Mat34>* host_bind = nullptr, Vec3 model_shift = {},
                              Vec3 model_turn = {}, float scale = 1.0f);

}  // namespace sacred
