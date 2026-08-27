#pragma once
// ============================================================================
//  AnimGraphRE.h — minimal Havok Behavior (hkb) type port for FO4 1.10.163 pre-NG
// ----------------------------------------------------------------------------
//  These types are NOT in vendored CommonLibF4 (only their VTABLE/RTTI IDs are).
//  The layouts below are Havok 2014.1 runtime classes — identical across every
//  2014-era Havok title — ported from the published, working FO4 plugins:
//    * Deweh/Native-Animation-Framework  (f4se-plugin/src/RE/hk.h)
//    * DCCStudios/F4-OpenAnimationReplacer (src/HavokTypes.h, HavokGraphUtils.cpp)
//
//  Nothing here came from disassembling FO4.exe. The static_assert()s at the end
//  of each block are the safety net: if the vendored RE primitives (hkArray,
//  hkRefPtr, hkReferencedObject, hkEnum) produce a different layout, the build
//  fails loudly instead of corrupting memory at runtime.
//
//  Our only WRITE lever is hkbClipGenerator::playbackSpeed (offset 0xB0, asserted).
//  We deliberately do NOT depend on the runtime localTime field (its offset is
//  inconsistently reported as 0x128 / 0x140 across sources) — ClipSpeed integrates
//  its own clip clock instead.
//
//  Assumes RE/Fallout.h (the umbrella include) is already pulled in via pch.h —
//  do not include individual RE headers here.
// ============================================================================

namespace RE
{
	// ---- forward declarations (referenced only as pointers / hkRefPtr) -------
	struct hkbBehaviorGraph;
	struct hkbCharacter;
	class  BShkbAnimationGraph;
	struct hkbVariableBindingSet;
	struct hkbNodeInfo;
	struct hkbClipTriggerArray;
	struct hkbBehaviorGraphData;
	struct hkbSymbolIdMap;
	struct hkbVariableValueSet;
	struct hkbNodePartitionInfo;
	struct hkbGenerateNodesJob;
	struct hkPseudoRandomGenerator;
	struct hkbRagdollDriver;
	struct hkbRagdollInterface;
	struct hkbCharacterControllerDriver;
	struct hkbFootIkDriver;
	struct hkbHandIkDriver;
	struct hkbDockingDriver;
	struct hkbCharacterSetup;
	struct hkbProjectData;
	struct hkbAnimationBindingSet;
	struct hkbSpatialQueryInterface;
	struct hkbWorld;
	struct hkaBoneAttachment;
	struct hkbEventQueue;
	struct hkbProjectAssetManager;
	struct hkbGeneratorOutput;

	struct BSAnimationGraphEvent;     // completed elsewhere (AnimEventHook.cpp); fwd-decl only
	class BSAnimationGraphChannel;
	class AnimVariableCacheInfo;
	struct hkbVariableValue;

	// ---- hkStringPtr ---------------------------------------------------------
	// Low bit of the pointer is an ownership flag; mask it when reading.
	struct hkStringPtr
	{
		const char* stringAndFlag;

		const char* data() const
		{
			return reinterpret_cast<const char*>(
				reinterpret_cast<std::uintptr_t>(stringAndFlag) & ~static_cast<std::uintptr_t>(1));
		}
		operator const char*() const { return data(); }
	};

	struct hkPointerMap
	{
		void*        elements;
		std::int32_t numElements;
		std::int32_t hashMod;
	};

	// ---- hkbBindable : hkReferencedObject (0x10) → size 0x30 -----------------
	struct hkbBindable : public hkReferencedObject
	{
		hkRefPtr<hkbVariableBindingSet>  variableBindingSet;  // 10
		hkArray<hkbBindable*>            cachedBindables;      // 18
		hkBool                           areBindablesCached;   // 28
		hkBool                           hasEnableChanged;     // 29
	};

	enum class hkbNodeTypeEnum : std::uint8_t
	{
		kClipGenerator = 0x4,
		kStateMachine  = 0x8,
	};

	// ---- hkbNode : hkbBindable (0x30) → size 0x50 ----------------------------
	struct hkbNode : public hkbBindable
	{
		enum class CloneState : std::int8_t
		{
			kDefault  = 0x0,
			kTemplate = 0x1,
			kClone    = 0x2
		};

		std::uint32_t                            userData;    // 30
		hkStringPtr                              name;        // 38
		std::uint16_t                            id;          // 40
		hkEnum<CloneState, std::int8_t>          cloneState;  // 42
		hkEnum<hkbNodeTypeEnum, std::uint8_t>    type;        // 43
		hkbNodeInfo*                             nodeInfo;    // 48
	};
	static_assert(sizeof(hkbNode) == 0x50);

	struct hkbGeneratorPartitionInfo
	{
		std::uint32_t boneMask[8];
		std::uint32_t partitionMask[1];
		std::int16_t  numBones;
		std::int16_t  numMaxPartitions;
	};

	struct hkbGeneratorSyncInfo
	{
		std::uint8_t syncPoints[0x80];
		float        duration;
		float        localTime;
		float        playbackSpeed;
		std::int8_t  numSyncPoints;
		bool         isCyclic;
		bool         isMirrored;
		bool         isAdditive;
		std::uint8_t activeInterval[0x14];
	};
	static_assert(sizeof(hkbGeneratorSyncInfo) == 0xA4);

	// ---- hkbGenerator : hkbNode (0x50) → size 0x88 ---------------------------
	struct hkbGenerator : public hkbNode
	{
		hkbGeneratorPartitionInfo partitionInfo;  // 50
		hkbGeneratorSyncInfo*     syncInfo;        // 78
		std::int8_t               pad80[4];        // 80
	};

	// ---- hkaAnimation (only duration is needed) ------------------------------
	struct hkaAnimation : public hkReferencedObject
	{
		std::int32_t type;                    // 10
		float        duration;                // 14
		std::int32_t numberOfTransformTracks; // 18
		std::int32_t numberOfFloatTracks;     // 1C
	};
	static_assert(offsetof(hkaAnimation, duration) == 0x14);

	// ---- hkbClipGenerator : hkbGenerator (0x88) ------------------------------
	//  playbackSpeed @ 0xB0 is our only write lever (asserted below).
	struct hkbClipGenerator : public hkbGenerator
	{
		hkStringPtr                    animationBundleName;        // 88
		hkStringPtr                    animationName;              // 90
		hkRefPtr<hkbClipTriggerArray>  triggers;                   // 98
		std::uint32_t                  userPartitionMask;          // A0
		float                          cropStartAmountLocalTime;   // A4
		float                          cropEndAmountLocalTime;     // A8
		float                          startTime;                  // AC
		float                          playbackSpeed;              // B0  <-- lever
		float                          enforcedDuration;           // B4
		float                          userControlledTimeFraction; // B8
		std::int16_t                   animationBindingIndex;      // BC
		std::int8_t                    mode;                       // BE
		std::int8_t                    flags;                      // BF

		// Runtime fields past the declared struct (best-effort, raw offsets from
		// F4-OpenAnimationReplacer). Used only for diagnostics — never required.
		void* GetAnimationControlRaw() const
		{
			return *reinterpret_cast<void* const*>(
				reinterpret_cast<const std::uint8_t*>(this) + 0xD0);
		}

		hkaAnimation* GetAnimation() const
		{
			auto ctrl = reinterpret_cast<std::uintptr_t>(GetAnimationControlRaw());
			if (!ctrl) return nullptr;
			auto bind = *reinterpret_cast<std::uintptr_t*>(ctrl + 0x38);
			if (!bind) return nullptr;
			return *reinterpret_cast<hkaAnimation**>(bind + 0x18);
		}

		// Live playback cursor. Offset disputed across sources (0x128 vs 0x140);
		// treat as DIAGNOSTIC ONLY and verify against the integrated clock in the
		// dump before ever trusting it for control.
		float GetLocalTimeRaw_0x140() const
		{
			return *reinterpret_cast<const float*>(
				reinterpret_cast<const std::uint8_t*>(this) + 0x140);
		}
		float GetLocalTimeRaw_0x128() const
		{
			return *reinterpret_cast<const float*>(
				reinterpret_cast<const std::uint8_t*>(this) + 0x128);
		}
	};
	static_assert(offsetof(hkbClipGenerator, playbackSpeed) == 0xB0,
		"hkbClipGenerator::playbackSpeed must land at 0xB0 — vendored hk primitives "
		"produced an unexpected layout; do not write to this field until resolved.");
	static_assert(offsetof(hkbClipGenerator, enforcedDuration) == 0xB4);

	// ---- hkbCharacter : hkReferencedObject -----------------------------------
	struct __declspec(novtable) hkbCharacter : public hkReferencedObject
	{
		virtual void getNearbyCharacters(float, void*) {}  // keeps NAF vtable shape

		void*                                          unk10;                     // 10
		hkArray<hkbCharacter*>                          nearbyCharacters;          // 18
		std::uint32_t                                  userData;                  // 28
		std::int16_t                                   currentLod;                // 2C
		std::int16_t                                   numTracksInLod;            // 2E
		hkbGeneratorOutput*                            generatorOutput;           // 30
		hkStringPtr                                    name;                      // 38
		hkRefPtr<hkbRagdollDriver>                     ragdollDriver;             // 40
		hkRefPtr<hkbRagdollInterface>                  ragdollInterface;          // 48
		hkRefPtr<hkbCharacterControllerDriver>         characterControllerDriver; // 50
		hkRefPtr<hkbFootIkDriver>                       footIkDriver;             // 58
		hkRefPtr<hkbHandIkDriver>                       handIkDriver;             // 60
		hkRefPtr<hkbDockingDriver>                      dockingDriver;            // 68
		hkRefPtr<hkReferencedObject>                    aiControlDriver;          // 70
		hkRefPtr<hkbCharacterSetup>                     setup;                    // 78
		hkRefPtr<hkbBehaviorGraph>                       behaviorGraph;           // 80  <-- target
		hkRefPtr<hkbProjectData>                         projectData;             // 88
		hkRefPtr<hkbAnimationBindingSet>                 animationBindingSet;     // 90
		hkbSpatialQueryInterface*                        spatialQueryInterface;   // 98
		hkbWorld*                                        world;                   // A0
		hkArray<hkaBoneAttachment*>                      boneAttachments;         // A8
		hkbEventQueue*                                   eventQueue;              // B8
		void*                                            characterLuaState;       // C0
		hkbProjectAssetManager*                          assetManager;            // C8
		std::int32_t                                     capabilities;            // D0
		std::int32_t                                     effectiveCapabilities;   // D4
	};
	static_assert(offsetof(hkbCharacter, behaviorGraph) == 0x80);

	// ---- hkbBehaviorGraph : hkbGenerator -------------------------------------
	struct hkbBehaviorGraph : public hkbGenerator
	{
		enum class VariableMode : std::int8_t {};
		struct GlobalTransitionData;

		hkEnum<VariableMode, std::int8_t>                variableMode;               // 88
		hkArray<std::uint16_t>                           uniqueIdPool;               // 90
		hkPointerMap*                                    idToStateMachineTemplateMap;// A0
		hkArray<std::int32_t>                            mirroredExternalIdMap;      // A8
		hkPseudoRandomGenerator*                         pseudoRandomGenerator;      // B8
		hkRefPtr<hkbGenerator>                           rootGenerator;              // C0  <-- root
		hkRefPtr<hkbBehaviorGraphData>                   data;                       // C8
		hkRefPtr<hkbBehaviorGraph>                       _template;                  // D0
		hkbGenerator*                                    rootGeneratorClone;         // D8
		hkArray<hkbNodeInfo*>*                            activeNodes;               // E0  <-- walk this
		hkRefPtr<GlobalTransitionData>                   globalTransitionData;       // E8
		hkRefPtr<hkbSymbolIdMap>                          eventIdMap;                // F0
		hkRefPtr<hkbSymbolIdMap>                          attributeIdMap;            // F8
		hkRefPtr<hkbSymbolIdMap>                          variableIdMap;             // 100
		hkRefPtr<hkbSymbolIdMap>                          characterPropertyIdMap;    // 108
		hkbVariableValueSet*                             variableValueSet;           // 110
		hkPointerMap*                                    nodeTemplateToCloneMap;     // 118
		hkPointerMap*                                    stateListenerTemplateToCloneMap; // 120
		hkArray<hkbNode*>                                recentlyCreatedClones;      // 128
		hkbNodePartitionInfo*                            nodePartitionInfo;          // 138
		std::int32_t                                     numIntermediateOutputs;     // 140
		hkArray<std::int16_t>                            intermediateOutputSizes;    // 148
		hkArray<hkbGenerateNodesJob*>                    jobs;                       // 158
		hkArray<void*>                                   allPartitionMemory;         // 168
		hkArray<std::int32_t>                            internalToRootVariableIdMap;// 178
		hkArray<std::int32_t>                            internalToCharacterCharacterPropertyIdMap; // 188
		hkArray<std::int32_t>                            internalToRootAttributeIdMap; // 198
		std::uint16_t                                   nextUniqueId;                // 1A8
		hkBool                                          isActive;                    // 1AA
		hkBool                                          isLinked;                    // 1AB
		hkBool                                          updateActiveNodes;           // 1AC
		hkBool                                          updateActiveNodesForEnable;  // 1AD
		hkBool                                          checkNodeValidity;           // 1AE
		hkBool                                          stateOrTransitionChanged;    // 1AF
	};
	static_assert(offsetof(hkbBehaviorGraph, rootGenerator) == 0xC0);
	static_assert(offsetof(hkbBehaviorGraph, activeNodes) == 0xE0);

	// ---- BShkbAnimationGraph -------------------------------------------------
	class BShkbAnimationGraph
	{
	public:
		std::uint8_t pad00[0x1C8];  // 000
		hkbCharacter character;     // 1C8

		hkbBehaviorGraph* GetBehaviorGraph() { return character.behaviorGraph._ptr; }
	};
	static_assert(offsetof(BShkbAnimationGraph, character) == 0x1C8);

	// ---- BSAnimationGraphManager --------------------------------------------
	//  Bethesda's internal BSTArray / small-array layouts differ between
	//  CommonLibF4 forks, so reproducing them member-by-member is fragile.
	//  Instead this is an opaque blob with raw-offset accessors, anchored on
	//  F4-OpenAnimationReplacer's confirmed layout (sizeof == 0xE0, graph @ 0x40,
	//  activeGraph @ 0xD8). The static_asserts below are compile-time validation:
	//  a layout mismatch is a build error, never a runtime memory corruption.
	//
	//    graph: BSTSmallArray<BSTSmartPointer<BShkbAnimationGraph>, 1>
	//           size @ 0x40, inline-or-heap storage @ 0x48.
	//           BSTSmartPointer<T> is a single T* at offset 0, so the storage is
	//           an array of BShkbAnimationGraph*. Inline when count <= 1.
	class BSAnimationGraphManager :
		public BSTEventSink<BSAnimationGraphEvent>,  // 00
		public BSIntrusiveRefCounted                 // 08
	{
	public:
		// Bases: BSTEventSink<T> (0x8) + BSIntrusiveRefCounted (0x4) = 0xC.
		std::uint8_t  pad0C[0x40 - 0x0C];  // 0C
		std::uint32_t graphCount;          // 40  (small-array _size)
		std::uint32_t pad44;               // 44
		void*         graphStorage;        // 48  (inline elem if count<=1, else heap ptr)
		std::uint8_t  pad50[0xD8 - 0x50];  // 50  (subManagers, eventQueue, variableCache, locks)
		std::uint32_t activeGraph;         // D8
		std::uint32_t generateDepth;       // DC

		BShkbAnimationGraph* GetGraph(std::uint32_t a_index) const
		{
			if (a_index >= graphCount) {
				return nullptr;
			}
			auto* const* data = (graphCount <= 1)
				? reinterpret_cast<BShkbAnimationGraph* const*>(&graphStorage)  // inline
				: reinterpret_cast<BShkbAnimationGraph* const*>(graphStorage);  // heap
			return data[a_index];
		}

		BShkbAnimationGraph* GetActiveGraph() const { return GetGraph(activeGraph); }

		// updateLock lives between variableCache and activeGraph. Its exact offset
		// is NOT yet confirmed for this fork — DO NOT lock on it until verified.
		// Read-only diagnostics below run lock-free with per-node sanity checks.
	};
	static_assert(sizeof(BSAnimationGraphManager) == 0xE0,
		"BSAnimationGraphManager size mismatch — adjust pads to match this CommonLibF4 fork.");
	static_assert(offsetof(BSAnimationGraphManager, graphCount) == 0x40);
	static_assert(offsetof(BSAnimationGraphManager, activeGraph) == 0xD8);
}
