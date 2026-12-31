#pragma once

#include "Recipe.h"

namespace SoulCollector
{
	enum class SummonKind : std::uint8_t
	{
		kMemory,   // from a gem, frozen ghost for a while (bEnableAlly = 0)
		kAlly,     // from a gem, fights for the player
		kExhibit,  // from the bestiary, free, never fights, stays near the player
		kHall,     // an exhibit pinned in place: the Hall of Souls, stays when the player leaves
	};

	enum class Behavior : std::uint8_t
	{
		kStand,   // exhibit, hall: frozen, optionally in a pose
		kFollow,  // exhibit, ally: walks after the player
		kWander,  // hall: lives around its spot
		kWait,    // ally: holds its position, still fights
	};

	struct Pose
	{
		const char* name;  // English, translated by Lang::T
		RE::FormID  idle;  // Skyrim.esm idle, 0 = none
	};
	// Poses for humanoid souls; creatures have no idles for these.
	inline constexpr std::array<Pose, 10> kPoses{ {
		{ "No pose", 0 },
		{ "Kneel", 0x0E8E51 },
		{ "Pray", 0x0F11E5 },
		{ "Blessing", 0x0F11ED },
		{ "Meditate", 0x0F6CBD },
		{ "Sit cross-legged", 0x0C4EFB },
		{ "Wounded", 0x0D873A },
		{ "Hands behind back", 0x0B240A },  // was IdleOffsetArmsCrossedStart: accepted, but the arms stay down
		{ "Warm hands", 0x019793 },
		{ "Examine", 0x075C3D },
	} };

	struct SummonInfo
	{
		RE::FormID  formID{ 0 };         // of the actor; while it is asleep (see Slot) an ID of our own that no form has
		std::string name;
		SummonKind  kind{ SummonKind::kExhibit };
		Behavior    behavior{ Behavior::kStand };
		int         pose{ 0 };
		bool        aggressive{ false };
		bool        isNPC{ false };
		float       remaining{ -1.0f };  // seconds, -1 = no limit
		std::string place;               // hall: where it stands
		// For tests (TestAPI.cpp).
		bool         awake{ false };     // has an actor in the world
		bool         loaded{ false };    // the actor's 3D is there
		bool         hidden{ false };
		bool         frozen{ false };
		bool         inCombat{ false };
		RE::FormID   baseID{ 0 };
		RE::FormID   packageID{ 0 };     // what the game runs now; FF ids are the engine's own copies (combat, bumping)
		RE::FormID   ownPackageID{ 0 };  // what the record tells it to run
		RE::FormID   cellID{ 0 };
		float        health{ 0.0f };
		float        maxHealth{ 0.0f };
		RE::NiPoint3 pos{};
		RE::NiPoint3 home{};
		float        yaw{ 0.0f };
		bool         hasHome{ false };
	};

	// All souls called into the world. Main thread only, except Published().
	//
	// Their actors are temporary and never go into the game's save: the co-save keeps the recipe, the orders and the
	// place, and the actor is made anew after loading. In the same way a soul that stays somewhere (a hall piece, an
	// exhibit or ally told to wait) falls asleep when the player leaves: only its Slot remains, and it wakes at
	// its place when the player is back.
	class Summons
	{
	public:
		static void InstallHooks();  // freezes posed exhibits like statuettes
		static constexpr std::uint32_t kRecordType = 'SUMN';
		static constexpr std::uint32_t kRecordVersion = 4;

		static Summons& Get();

		void CallFromGem(const SoulRecipe& a_recipe, RE::TESObjectREFR* a_thrown = nullptr);  // ally or memory, by config; a_thrown = the gem lying in the world
		void OnGemThrown(RE::ObjectRefHandle a_gem);     // any thread: Tick calls its soul once it has landed
		bool SummonExhibit(const SoulRecipe& a_recipe);  // false when the limit is reached or one is already out
		void SetBehavior(RE::FormID a_id, Behavior a_behavior);
		void SetPose(RE::FormID a_id, int a_pose);
		void SetAggressive(RE::FormID a_id, bool a_aggressive);
		void Place(RE::FormID a_id, const RE::NiPoint3& a_pos, float a_yaw, bool a_commit);  // manipulator; commit re-anchors a hall piece
		void FaceMe(RE::FormID a_id);
		void Pin(RE::FormID a_id);                       // exhibit -> Hall of Souls, stays where it stands
		void ToggleInSight();                            // the summon under the crosshair: its main two behaviors
		void Dismiss(RE::FormID a_id);
		void DismissHall();  // everyone pinned, wherever they are
		void DismissAll();                               // everything except the Hall of Souls
		void ClearMemories();                            // before saving

		void Tick(float a_delta);
		void TickCooldowns(float a_delta);

		[[nodiscard]] bool HasExhibit(const std::string& a_name, bool a_hall) const;
		[[nodiscard]] bool IsSummon(const RE::TESObjectREFR* a_ref) const;
		[[nodiscard]] std::vector<SummonInfo> List() const;       // main thread
		[[nodiscard]] std::vector<SummonInfo> Published() const;  // any thread: copy refreshed every tick

		void OnSave(SKSE::SerializationInterface* a_intfc);
		void OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version, std::uint32_t a_length);
		void OnGameLoaded();  // brings back the summons kept in the co-save
		void OnPreLoad();     // another save is about to load: take the actors out of the world first
		void OnRevert();

	private:
		struct Slot
		{
			RE::FormID          uid{ 0 };
			bool                gone{ false };       // removed, waiting to be erased
			RE::ObjectRefHandle handle;              // empty while asleep
			RE::FormID          body{ 0 };           // the NPC record (SoulBody)
			SoulRecipe          recipe;
			SummonKind          kind{ SummonKind::kExhibit };
			Behavior            behavior{ Behavior::kStand };
			int                 pose{ 0 };
			bool                aggressive{ false };
			float               elapsed{ 0.0f };     // since it was called
			int                 ring{ -1 };          // exhibit place around the player
			std::string         place;               // hall: cell or location name

			// Where it stays; followers have none.
			bool                hasHome{ false };
			RE::NiPoint3        home{};
			float               homeYaw{ 0.0f };
			FormKey             homeCell;            // interiors
			FormKey             homeWorld;           // exteriors

			// The actor now in the world.
			float               age{ 0.0f };         // since it was placed
			float               away{ 0.0f };        // without 3D, or left far behind
			bool                dressed{ false };
			bool                shaded{ false };
			float               shadeIn{ 0.0f };     // seconds until the ghost effect: what was just put on needs its 3D first
			bool                loaded{ false };
			bool                hidden{ false };
			bool                settle{ false };     // let it sink to the floor before it is pinned
			RE::FormID          package{ 0 };
			float               deadFor{ 0.0f };
			float               doomed{ 0.0f };      // since the soul link dealt it a deadly blow
			float               health{ -1.0f };     // ally: carried over sleep and saves, -1 = full
			float               lastHealth{ -1.0f }; // ally: health last frame, for link upkeep
			bool                shattered{ false };
			int                 poseStage{ 0 };      // 1 = settle, 2 = out of the old pose, 3 = holding until it freezes
			float               poseTimer{ 0.0f };
			float               poseStill{ 0.0f };   // how long the skeleton has not moved in front of the camera
			RE::NiPoint3        poseProbe{};         // where a hand and the head were, to see that it moves
			// Motion report for the log, for a while after each order (bLogMotion).
			float               reportFor{ 0.0f };
			float               reportWindow{ 0.0f };
			int                 frames{ 0 };
			int                 movedFrames{ 0 };
			float               path{ 0.0f };
			float               longestStep{ 0.0f };
			RE::NiPoint3        lastPos{};
			std::array<RE::NiPoint3, 3> lastBone{};  // kReportBones, relative to the actor
			std::array<float, 3>        boneStep{};

			[[nodiscard]] bool Stays() const { return behavior != Behavior::kFollow && kind != SummonKind::kMemory; }
			[[nodiscard]] bool Pinned() const { return behavior == Behavior::kStand && kind != SummonKind::kMemory; }
		};

		// An actor on its way out of the world: hidden, disabled, and deleted when the game has let go of it.
		struct Leaving
		{
			RE::ObjectRefHandle handle;
			RE::FormID          body{ 0 };
			bool                release{ false };  // give the record back afterwards
			SoulRecipe          recipe;            // for the release
			bool                asked{ false };    // Disable was called
			float               time{ 0.0f };      // since then
			float               quiet{ 0.0f };     // without 3D and process
		};

		Slot       NewSlot(const SoulRecipe& a_recipe, SummonKind a_kind, Behavior a_behavior) const;
		RE::Actor* Spawn(Slot& a_slot, const RE::NiPoint3& a_pos, float a_yaw);          // makes the actor
		RE::Actor* SpawnNearPlayer(Slot& a_slot);                                        // at its place around the player
		void       Sleep(Slot& a_slot);                                                  // takes the actor away, keeps the slot
		void       Leave(RE::Actor* a_actor, RE::FormID a_body);                         // the only way an actor leaves the world
		void       TickLeaving(float a_delta);
		void       ClearWorld();                                                         // before another game: everyone out at once
		bool       Wake(Slot& a_slot);                                                   // false: its place is not loaded
		static bool HomeLoaded(const Slot& a_slot);
		static void SetHome(Slot& a_slot, RE::Actor* a_actor);
		static void Hold(RE::Actor* a_actor, Slot& a_slot);                              // pinned: keeps it on its spot
		static void Hide(RE::Actor* a_actor, Slot& a_slot, bool a_hide);
		void       Setup(RE::Actor* a_actor, Slot& a_slot);                              // once per actor
		void       Apply(RE::Actor* a_actor, Slot& a_slot);                              // behavior and pose; again whenever the 3D reloads
		void       TickPose(RE::Actor* a_actor, Slot& a_slot, float a_delta);
		bool       Upkeep(RE::Actor* a_actor, Slot& a_slot, float a_delta);
		void       Shatter(Slot& a_slot, const char* a_why, const char* a_message);
		void       Remove(Slot& a_slot);
		void       EraseGone();
		static void Report(RE::Actor* a_actor, Slot& a_slot, float a_delta);
		Slot*      Find(RE::FormID a_id);
		static void Dress(RE::Actor* a_actor, const SoulRecipe& a_recipe);
		static void UsePackage(RE::Actor* a_actor, Slot& a_slot, RE::FormID a_package);
		int        FreeExhibitIndex() const;
		float      Limit(const Slot& a_slot) const;

		void TickThrown(float a_delta);

		std::mutex                   thrownMutex_;
		RE::ObjectRefHandle          thrown_;     // the last gem thrown, waiting to land
		float                        thrownFor_{ 0.0f };
		std::vector<Slot>            slots_;
		std::vector<Leaving>         leaving_;
		bool                         loading_{ false };  // between OnPreLoad and OnGameLoaded
		std::vector<Slot>            pending_;    // from the co-save, taken over after the game has loaded
		std::vector<RE::FormID>      pendingIDs_; // saves made before 1.0: the actor in the save, else 0
		float                        wakeTimer_{ 0.0f };
		float                        quiet_{ 0.0f };     // after a load: nobody wakes until it runs out
		std::map<std::string, float> cooldowns_;  // soul name -> seconds until it can be called from a gem again
		mutable std::mutex           publishedMutex_;
		std::vector<SummonInfo>      published_;
	};
}
