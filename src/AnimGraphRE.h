#pragma once
// ============================================================================
//  AnimGraphRE.h — minimal Havok Behavior (hkb) type port for FO4 1.10.163 pre-NG.
//  Not in vendored CommonLibF4 (only VTABLE/RTTI IDs are). Ported from
//  Deweh/Native-Animation-Framework and DCCStudios/F4-OpenAnimationReplacer, not
//  disassembly — see ARCHITECTURE.md#AnimGraphRE for provenance and the
//  static_assert safety-net rationale. Only write lever: hkbClipGenerator::playbackSpeed
//  (0xB0, asserted). Assumes RE/Fallout.h is already pulled in via pch.h.
// ============================================================================

namespace RE
{
	// ---- forward declarations (referenced only as pointers / hkRefPtr) -------
	struct hkbBehaviorGraph;
	struct hkbCharacter;
	class  BShkbAnimationGraph;
	struct hkbVariableBindingSet;
	struct hkbNodeInfo;
	struct hkbEventPayload;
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

	// ---- hkbStateMachine : hkbGenerator (0x88) -------------------------------
	//  currentStateID @ 0xC0 confirmed via Ghidra (hkbStateMachine::setCurrentStateID, 0x18A0A00).
	//  Only currentStateID is used; see ARCHITECTURE.md#Fidgets.
	struct hkbStateMachine : public hkbGenerator
	{
		std::uint8_t  pad88[0x20];                    // 88
		std::int32_t  startStateID;                   // A8
		std::int32_t  returnToPreviousStateEventID;   // AC
		std::int32_t  randomTransitionEventID;        // B0
		std::int32_t  transitionToNextHigherStateID;  // B4
		std::int32_t  transitionToNextLowerStateID;   // B8
		std::int32_t  syncVariableIndex;              // BC
		std::int32_t  currentStateID;                 // C0  <-- target
		bool          wrapAroundStateID;              // C4
		std::int8_t   maxSimultaneousTransitions;     // C5
		std::uint8_t  startStateMode;                 // C6
		std::uint8_t  selfTransitionMode;             // C7
		bool          isActive;                       // C8
		std::uint8_t  pad89[7];                       // C9
		std::uint8_t  states[0x10];                   // D0
		std::uint8_t  wildcardTransitions[0x10];      // E0
		std::uint8_t  activeTransitionsEtc[0x40];     // F0
		float         timeInState;                    // 130
		float         lastLocalTime;                  // 134
		std::int32_t  previousStateID;                // 138
		std::int32_t  nextStartStateIndexOverride;    // 13C
		bool          stateOrTransitionChanged;       // 140
		bool          echoNextUpdate;                 // 141
		std::uint16_t currentStateIndexAndEntered;    // 142
	};
	static_assert(offsetof(hkbStateMachine, currentStateID) == 0xC0);
	static_assert(offsetof(hkbStateMachine, nextStartStateIndexOverride) == 0x13C);

	// ---- hkaAnimation (only duration is needed) ------------------------------
	struct hkaAnimation : public hkReferencedObject
	{
		std::int32_t type;                    // 10
		float        duration;                // 14
		std::int32_t numberOfTransformTracks; // 18
		std::int32_t numberOfFloatTracks;     // 1C
	};
	static_assert(offsetof(hkaAnimation, duration) == 0x14);

	// ---- hkbClipTrigger / hkbClipTriggerArray --------------------------------
	//  Confirmed via Ghidra — see ARCHITECTURE.md#ClipSpeed for the RE trail.
	struct hkbClipTrigger
	{
		float                       localTime;            // 00 — see relativeToEndOfClip
		std::uint8_t                pad04[4];             // 04
		std::int32_t                eventId;              // 08
		std::uint8_t                pad0C[4];             // 0C
		hkRefPtr<hkbEventPayload>   eventPayload;          // 10
		bool                        relativeToEndOfClip;  // 18
		bool                        acyclic;               // 19
		bool                        isAnnotation;          // 1A
		std::uint8_t                pad1B[5];             // 1B
	};
	static_assert(sizeof(hkbClipTrigger) == 0x20);
	static_assert(offsetof(hkbClipTrigger, eventId) == 0x08);
	static_assert(offsetof(hkbClipTrigger, eventPayload) == 0x10);
	static_assert(offsetof(hkbClipTrigger, relativeToEndOfClip) == 0x18);

	struct hkbClipTriggerArray : public hkReferencedObject  // 0x10 -> size 0x20
	{
		hkbClipTrigger* triggersData;              // 10
		std::int32_t    triggersSize;              // 18
		std::int32_t    triggersCapacityAndFlags;  // 1C
	};
	static_assert(sizeof(hkbClipTriggerArray) == 0x20);
	static_assert(offsetof(hkbClipTriggerArray, triggersData) == 0x10);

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

		// Raw offsets past the declared struct (F4-OpenAnimationReplacer). Diagnostics only.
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

		// Live playback cursor. Sources disagreed (0x128 vs 0x140); 0x140 confirmed by ClipSpeed's in-game behavior.
		float GetLocalTimeRaw_0x140() const
		{
			return *reinterpret_cast<const float*>(
				reinterpret_cast<const std::uint8_t*>(this) + 0x140);
		}
	};
	static_assert(offsetof(hkbClipGenerator, playbackSpeed) == 0xB0,
		"unexpected layout from vendored hk primitives — do not write until resolved.");
	static_assert(offsetof(hkbClipGenerator, enforcedDuration) == 0xB4);
	static_assert(offsetof(hkbClipGenerator, triggers) == 0x98,
		"triggers offset must match hkbClipGenerator::update's trigger-processing reads — see ARCHITECTURE.md#ClipSpeed.");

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
	//  Opaque blob with raw-offset accessors (member-by-member BSTArray reproduction is fragile
	//  across CommonLibF4 forks) — anchored on F4-OpenAnimationReplacer's layout (sizeof 0xE0,
	//  graph @ 0x40, activeGraph @ 0xD8). graph: BSTSmallArray<BSTSmartPointer<BShkbAnimationGraph>, 1>,
	//  size @ 0x40, inline-or-heap storage @ 0x48, inline when count <= 1.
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

		// updateLock's exact offset is unconfirmed for this fork — do not lock on it.
	};
	static_assert(sizeof(BSAnimationGraphManager) == 0xE0,
		"BSAnimationGraphManager size mismatch — adjust pads to match this CommonLibF4 fork.");
	static_assert(offsetof(BSAnimationGraphManager, graphCount) == 0x40);
	static_assert(offsetof(BSAnimationGraphManager, activeGraph) == 0xD8);
}
