#pragma once
#include "pch.h"

namespace SkeletonUtils
{
	inline RE::NiNode* CreateBone(const char* a_name)
	{
		// NiNode(0) is the standard constructor for a basic node in CommonLibF4
		auto* newBone = new RE::NiNode(0);
		if (newBone) {
			newBone->name = a_name;
		}
		return newBone;
	}

	inline RE::NiNode* InsertBone(RE::NiAVObject* a_root, RE::NiNode* a_target, const char* a_name)
	{
		if (!a_root || !a_target) return nullptr;

		RE::NiNode* inserted = static_cast<RE::NiNode*>(a_root->GetObjectByName(RE::BSFixedString(a_name)));

		if (!inserted) {
			inserted = CreateBone(a_name);
			if (!inserted) return nullptr;

			RE::NiNode* parent = a_target->parent;
			if (parent) {
				parent->AttachChild(inserted, true);
			}

			inserted->local.translate = { 0.f, 0.f, 0.f };
			inserted->local.rotate.MakeIdentity();
			inserted->local.scale = 1.0f;

			inserted->AttachChild(a_target, true);

			return inserted;
		} else {
			// If already inserted, ensure the target is still its child (safeguard against skeleton resets)
			if (a_target->parent != inserted) {
				RE::NiNode* parent = a_target->parent;
				if (parent) {
					parent->AttachChild(inserted, true);
				}
				inserted->AttachChild(a_target, true);
			}
		}
		return inserted;
	}
}