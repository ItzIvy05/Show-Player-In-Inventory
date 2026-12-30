#include "MenuPose.h"

#include "Settings.h"

namespace
{
    using ManagerPtr = RE::BSTSmartPointer<RE::BSAnimationGraphManager>;
    using GraphSink  = RE::BSTEventSink<RE::BSAnimationGraphEvent>;

    // building a graph, installing it on its holder, and binding it to the loaded 3D
    using BuildGraphs_t = void(RE::TESObjectREFR*);
    using Install_t     = bool(RE::IAnimationGraphManagerHolder*, ManagerPtr&);
    using BindTo3D_t    = bool(RE::IAnimationGraphManagerHolder*);
    const REL::RelocationID BUILD_GRAPHS{ 19709, 20103 };
    const REL::RelocationID INSTALL     { 32156, 32900 };
    const REL::RelocationID BIND_TO_3D  { 32150, 32894 };

    // part of the view switch: swaps which of the player's two graphs (body, first person) is active
    using FlipActive_t = void(RE::PlayerCharacter*);
    const REL::RelocationID FLIP_ACTIVE { 39650, 40737 };

    constexpr std::size_t PLAYER_UPDATE = 0xAD;

    ManagerPtr              world;
    std::vector<GraphSink*> worldSinks;  // other plugins' on it, as it was caught
    ManagerPtr              standIn;     // kept between menus while its 3D and the gear in hand are the same
    RE::NiAVObject*         standIn3D = nullptr;
    RE::NiAVObject*         world3D[2]{};

    bool active   = false;
    bool stepping = false;

    float        speedAtOpen = 0.0f;
    RE::NiPoint3 locationAtOpen;

    // Feet of Skyrim does its own foot IK, so its master switch is off for the menu, on the one build it was read from
    constexpr std::uint32_t  FOS_STAMP       = 0x6A5971C6;
    constexpr std::uint32_t  FOS_SIZE        = 0x111000;
    constexpr std::uintptr_t FOS_ENABLED_RVA = 0xFBE40;

    std::uint8_t* fosEnabled = nullptr;
    std::uint8_t  fosSaved   = 1;
    bool          fosHeld    = false;

    void FindFeetOfSkyrim()
    {
        const HMODULE module = ::GetModuleHandleW(L"FeetOfSkyrim.dll");
        if (!module) {
            return;
        }
        const auto  base = reinterpret_cast<std::uintptr_t>(module);
        const auto* dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt   = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->FileHeader.TimeDateStamp != FOS_STAMP || nt->OptionalHeader.SizeOfImage != FOS_SIZE) {
            logger::info("[MenuPose] Feet of Skyrim build {:#010x} isn't the one read, so its foot IK stays on in menus.",
                nt->FileHeader.TimeDateStamp);
            return;
        }
        auto* flag = reinterpret_cast<std::uint8_t*>(base + FOS_ENABLED_RVA);
        if (*flag > 1) {
            logger::warn("[MenuPose] Feet of Skyrim's switch reads {:#x}, not a bool, so it's left alone.", *flag);
            return;
        }
        fosEnabled = flag;
    }

    void HoldFeetOfSkyrim()
    {
        if (fosEnabled && !fosHeld) {
            fosSaved    = *fosEnabled;
            *fosEnabled = 0;
            fosHeld     = true;
        }
    }

    void ReleaseFeetOfSkyrim()
    {
        if (fosHeld) {
            *fosEnabled = fosSaved;
            fosHeld     = false;
        }
    }

    // what the hands hold. an equip in a menu only reaches the stand-in, so after a change the world gets a fresh graph
    struct Gear
    {
        RE::TESForm* right = nullptr;
        RE::TESForm* left  = nullptr;
        bool operator==(const Gear&) const = default;
    };
    Gear gearAtOpen;
    Gear standInGear;

    Gear GearOf(RE::PlayerCharacter* player)
    {
        return { player->GetEquippedObject(false), player->GetEquippedObject(true) };
    }

    constexpr const char* HAND_VARIABLES[] = { "iRightHandEquipped", "iLeftHandEquipped", "iRightHandType", "iLeftHandType" };

    bool drawnAtOpen      = false;  // the stand-in drew, so it isn't kept for a menu opened sheathed
    bool finishedSheathe  = false;  // opened mid-sheathe, so the stand-in played it out and isn't kept
    bool standInSneaking  = false;  // the stand-in's crouched, kept with it

    // stepped inside one paused frame, so a draw or sheathe is over before anything's drawn. 2 s covers any vanilla clip, and
    // 1.2 s more its blend into idle
    constexpr float STEP         = 1.0f / 30.0f;
    constexpr int   SEEK_STEPS   = 60;
    constexpr int   SETTLE_STEPS = 36;

    // queued while paused, the sound of a draw or sheathe would play as the menu closes
    class EquipSoundsMuted
    {
    public:
        explicit EquipSoundsMuted(RE::PlayerCharacter* player)
        {
            Take(player->GetEquippedObject(false));
            Take(player->GetEquippedObject(true));
        }
        ~EquipSoundsMuted()
        {
            for (auto& [weapon, sounds] : saved) {
                weapon->equipSound   = sounds.first;
                weapon->unequipSound = sounds.second;
            }
        }
        EquipSoundsMuted(const EquipSoundsMuted&)            = delete;
        EquipSoundsMuted& operator=(const EquipSoundsMuted&) = delete;

    private:
        void Take(RE::TESForm* form)
        {
            auto* weapon = form ? form->As<RE::TESObjectWEAP>() : nullptr;
            if (!weapon || saved.contains(weapon)) {
                return;
            }
            saved.emplace(weapon, std::pair{ weapon->equipSound, weapon->unequipSound });
            weapon->equipSound   = nullptr;
            weapon->unequipSound = nullptr;
        }

        std::unordered_map<RE::TESObjectWEAP*, std::pair<RE::BGSSoundDescriptorForm*, RE::BGSSoundDescriptorForm*>> saved;
    };

    // on whichever graph is in
    bool StepTo(RE::PlayerCharacter* player, bool draw)
    {
        auto*      state  = player->AsActorState();
        const auto target = draw ? RE::WEAPON_STATE::kDrawn : RE::WEAPON_STATE::kSheathed;
        const EquipSoundsMuted muted(player);
        stepping = true;
        player->DrawWeaponMagicHands(draw);
        int steps = 0;
        for (; steps < SEEK_STEPS && state->GetWeaponState() != target; ++steps) {
            player->UpdateAnimation(STEP);
        }
        const bool arrived = state->GetWeaponState() == target;
        for (int i = 0; i < SETTLE_STEPS; ++i) {
            player->UpdateAnimation(STEP);
        }
        stepping = false;
        if (!arrived) {
            logger::warn("[MenuPose] the {} didn't finish in {} steps, weapon state {}.", draw ? "draw" : "sheathe", steps,
                         static_cast<int>(state->GetWeaponState()));
        }
        return arrived;
    }

    // a fresh graph stands upright, so it's crouched to match a player who's sneaking, or stood back up if they've stopped
    void MatchSneak(RE::PlayerCharacter* player, bool& crouched)
    {
        const bool sneaking = player->IsSneaking();
        if (sneaking == crouched) {
            return;
        }
        stepping = true;
        player->SetGraphVariableBool("IsSneaking", sneaking);
        player->NotifyAnimationGraph(sneaking ? "SneakStart" : "SneakStop");
        for (int i = 0; i < SETTLE_STEPS; ++i) {
            player->UpdateAnimation(STEP);
        }
        stepping = false;
        crouched = sneaking;
    }

    // a fresh graph stands unarmed, so a weapon that's out is drawn on it. one caught mid-draw or mid-sheathe plays the whole move
    void MatchWeapon(RE::PlayerCharacter* player)
    {
        using WS = RE::WEAPON_STATE;
        auto*      state = player->AsActorState();
        const auto at    = state ? state->GetWeaponState() : WS::kSheathed;
        drawnAtOpen      = at == WS::kDrawn;
        finishedSheathe  = false;
        if (at == WS::kWantToDraw || at == WS::kDrawing || at == WS::kWantToSheathe || at == WS::kSheathing) {
            const bool toDrawn = at == WS::kWantToDraw || at == WS::kDrawing;
            state->actorState2.weaponState = WS::kSheathed;
            bool done = StepTo(player, true);
            if (done && !toDrawn) {
                done            = StepTo(player, false);
                finishedSheathe = true;
            }
            drawnAtOpen = toDrawn && done;
            return;
        }
        if (!drawnAtOpen) {
            return;
        }
        state->actorState2.weaponState = WS::kSheathed;
        if (!StepTo(player, true)) {
            state->actorState2.weaponState = WS::kDrawn;
        }
    }

    // drawn again if something put it away, so the parked graph comes back to the weapon it was caught with
    void RestoreWeapon(RE::PlayerCharacter* player)
    {
        auto* state = player->AsActorState();
        if (drawnAtOpen && state && state->GetWeaponState() != RE::WEAPON_STATE::kDrawn) {
            StepTo(player, true);
        }
    }

    RE::MiddleHighProcessData* MiddleHigh(RE::PlayerCharacter* player)
    {
        auto* process = player ? player->GetActorRuntimeData().currentProcess : nullptr;
        return process ? process->middleHigh : nullptr;
    }

    bool WorldHeld()
    {
        auto* ui   = RE::UI::GetSingleton();
        auto* main = RE::Main::GetSingleton();
        return (ui && ui->GameIsPaused()) || (main && main->GetRuntimeData().freezeTime);
    }

    void PutBackByHand(RE::MiddleHighProcessData* middleHigh, const ManagerPtr& manager)
    {
        middleHigh->animationGraphManager  = manager;
        middleHigh->animationVariableCache = manager ? &manager->variableCache : nullptr;
    }

    // the graphs of the weapons in hand, as a bow's string has its own. one just equipped can still be in the buffered set
    std::vector<ManagerPtr> WeaponGraphs(RE::PlayerCharacter* player)
    {
        std::vector<ManagerPtr> graphs;
        const auto add = [&](const auto& objects) {
            for (const auto& object : objects) {
                const auto graph = object.weaponManager ? object.weaponManager->animationGraphManager : ManagerPtr{};
                if (graph && std::ranges::none_of(graphs, [&](const auto& other) { return other.get() == graph.get(); })) {
                    graphs.push_back(graph);
                }
            }
        };
        for (const bool firstPerson : { false, true }) {
            if (const auto& biped = player->GetBiped(firstPerson)) {
                add(biped->objects);
                add(biped->bufferedObjects);
            }
        }
        return graphs;
    }

    // weapon graphs hang on the player's, and one equipped in the menu only goes on the stand-in. so they're moved to whichever
    // graph comes in, or a bow's string stops moving. the game keeps a flag in each pointer's low bit, so they're handled as numbers
    void CarryWeaponGraphs(RE::PlayerCharacter* player, const ManagerPtr& from, const ManagerPtr& to)
    {
        constexpr std::uintptr_t FLAG = 1;

        const auto inHand = WeaponGraphs(player);
        const auto slots  = [](const ManagerPtr& manager) {
            auto& graphs = manager->subManagers;
            return std::span{ reinterpret_cast<std::uintptr_t*>(graphs.data()), graphs.size() };
        };
        const auto find = [&](std::uintptr_t slot) {
            return std::ranges::find_if(inHand, [&](const auto& graph) { return reinterpret_cast<std::uintptr_t>(graph.get()) == (slot & ~FLAG); });
        };

        std::vector<std::uintptr_t> carried;
        {
            RE::BSSpinLockGuard guard{ from->GetRuntimeData().dependentManagerLock };
            std::ranges::copy_if(slots(from), std::back_inserter(carried), [&](std::uintptr_t slot) { return find(slot) != inHand.end(); });
        }

        RE::BSSpinLockGuard guard{ to->GetRuntimeData().dependentManagerLock };
        auto&               graphs = to->subManagers;
        for (std::uint32_t i = graphs.size(); i-- > 0;) {
            if (const auto on = slots(to); find(on[i]) == inHand.end()) {
                std::copy(on.begin() + i + 1, on.end(), on.begin() + i);
                on.back() = 0;
                graphs.pop_back();
            }
        }
        for (const auto slot : carried) {
            if (std::ranges::any_of(slots(to), [&](std::uintptr_t other) { return (other & ~FLAG) == (slot & ~FLAG); })) {
                continue;
            }
            // two refs are ours: the weapon's and inHand's. any more means the game's list counts too, so this one has to
            constexpr std::uint32_t OURS = 2;
            if (const auto& graph = *find(slot); graph->GetRefCount() > OURS) {
                graph->IncRef();
            }
            graphs.push_back(nullptr);
            slots(to).back() = slot;
        }
    }

    // bound channels copy the actor's speed, direction, and turn into the graph, so without them the stand-in stays idle
    void Quiet(RE::PlayerCharacter* player)
    {
        standIn->boundChannels.clear();
        standIn->bumpedChannels.clear();
        player->SetGraphVariableFloat("Speed", 0.0f);
        player->SetGraphVariableFloat("Direction", 0.0f);
        player->SetGraphVariableFloat("TurnDelta", 0.0f);
        // foot IK reaches for ground the stand-in isn't on, so after a fall the body sits too high or low
        player->SetGraphVariableBool("bHumanoidFootIKDisable", true);
        HoldFeetOfSkyrim();
    }

    // a stand-in would cut off a cast that carries on through the menu, so the player keeps their own graph then
    bool Casting(RE::PlayerCharacter* player)
    {
        for (const auto source : { RE::MagicSystem::CastingSource::kLeftHand, RE::MagicSystem::CastingSource::kRightHand,
                                   RE::MagicSystem::CastingSource::kOther }) {
            auto* const caster = player->GetMagicCaster(source);
            if (caster && caster->state.get() != RE::MagicCaster::State::kNone) {
                return true;
            }
        }
        return false;
    }

    bool InGame(std::uintptr_t address)
    {
        static const auto game = [] {
            const auto  base = reinterpret_cast<std::uintptr_t>(::GetModuleHandleW(nullptr));
            const auto* dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto* nt   = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
            return std::pair{ base, base + nt->OptionalHeader.SizeOfImage };
        }();
        return address >= game.first && address < game.second;
    }

    // other plugins' sinks for the world graph's events, which a fresh graph lacks. the build adds the game's own
    std::vector<GraphSink*> PluginSinks(const ManagerPtr& manager)
    {
        std::vector<GraphSink*> sinks;
        if (!manager) {
            return sinks;
        }
        for (const auto& graph : manager->graphs) {
            if (!graph) {
                continue;
            }
            const RE::BSTEventSource<RE::BSAnimationGraphEvent>* source = graph.get();
            for (auto* sink : source->sinks) {
                // the game's by where its class's vtable is
                if (sink && !InGame(*reinterpret_cast<const std::uintptr_t*>(sink)) && std::ranges::find(sinks, sink) == sinks.end()) {
                    sinks.push_back(sink);
                }
            }
        }
        return sinks;
    }

    // put back on the world graph, as some plugins only add their sinks again for a new 3D
    void Rejoin(RE::PlayerCharacter* player)
    {
        for (auto* sink : worldSinks) {
            player->RemoveAnimationGraphEventSink(sink);
            player->AddAnimationGraphEventSink(sink);
        }
        worldSinks.clear();
    }

    // the view can switch while a graph's swapped out, so each takes the active one from the other. otherwise every second menu
    // opened from first person sends the player's events to the wrong graph
    void MatchActive(RE::PlayerCharacter* player, std::uint32_t wanted)
    {
        auto* middleHigh = MiddleHigh(player);
        auto* manager    = middleHigh ? middleHigh->animationGraphManager.get() : nullptr;
        if (!manager || manager->graphs.size() != 2 || manager->GetRuntimeData().activeGraph == wanted) {
            return;
        }
        static REL::Relocation<FlipActive_t> flip{ FLIP_ACTIVE };
        flip(player);
    }

    // the stand-in followed the equips, so a fresh world graph takes its hand state, and draws a weapon that's out
    bool Rebuild(RE::PlayerCharacter* player, RE::MiddleHighProcessData* middleHigh)
    {
        std::int32_t hand[4]{};
        bool         had[4]{};
        for (int i = 0; i < 4; ++i) {
            had[i] = player->GetGraphVariableInt(HAND_VARIABLES[i], hand[i]);
        }
        middleHigh->animationGraphManager.reset();
        middleHigh->animationVariableCache = nullptr;
        static REL::Relocation<BuildGraphs_t> build{ BUILD_GRAPHS };
        build(player);
        if (!middleHigh->animationGraphManager || middleHigh->animationGraphManager == standIn) {
            logger::warn("[MenuPose] no fresh world graph came back, so the parked one goes back as caught.");
            PutBackByHand(middleHigh, standIn);
            return false;
        }
        CarryWeaponGraphs(player, standIn, middleHigh->animationGraphManager);
        MatchActive(player, standIn->GetRuntimeData().activeGraph);
        for (int i = 0; i < 4; ++i) {
            if (had[i]) {
                player->SetGraphVariableInt(HAND_VARIABLES[i], hand[i]);
            }
        }
        bool crouched = false;
        MatchSneak(player, crouched);
        auto* state = player->AsActorState();
        if (state && state->GetWeaponState() == RE::WEAPON_STATE::kDrawn) {
            state->actorState2.weaponState = RE::WEAPON_STATE::kSheathed;
            StepTo(player, true);
        }
        return true;
    }

    // another plugin can play using a potion, food, or ingredient on the player's graph, and wait for its events. those are lost
    // with the stand-in, so the world graph goes back first. hooked as the first menu opens, to be ahead of theirs
    struct UseItemHook
    {
        static void Use(RE::ActorEquipManager* a_self, RE::Actor* a_actor, RE::TESBoundObject* a_object, std::uint64_t a_unk)
        {
            const bool consumed = a_object && (a_object->Is(RE::FormType::AlchemyItem) || a_object->Is(RE::FormType::Ingredient));
            if (active && !stepping && taken && consumed && a_actor && a_actor->IsPlayerRef()) {
                MenuPose::End();
            }
            _Use(a_self, a_actor, a_object, a_unk);
        }

        static void Install()
        {
            static bool installed = false;
            if (std::exchange(installed, true)) {
                return;
            }
            REL::Relocation<std::uintptr_t> site{ RELOCATION_ID(37938, 38894), REL::VariantOffset(0xE5, 0x170, 0xE5) };
            if (*reinterpret_cast<const std::uint8_t*>(site.address()) != 0xE8) {
                return;
            }
            _Use  = SKSE::GetTrampoline().write_call<5>(site.address(), Use);
            taken = !InGame(_Use.address());
        }

        static inline REL::Relocation<decltype(Use)> _Use;
        static inline bool                           taken = false;  // another plugin's on the call
    };

    // at the top of the player's update, which only runs with the world running
    struct PlayerUpdateHook
    {
        static void Update(RE::PlayerCharacter* a_this, float a_delta)
        {
            if (active && !stepping && !WorldHeld()) {
                MenuPose::End();
            }
            _Update(a_this, a_delta);
        }

        static inline REL::Relocation<decltype(Update)> _Update;
    };
}

namespace MenuPose
{
    void Install()
    {
        REL::Relocation<std::uintptr_t> vtbl{ RE::PlayerCharacter::VTABLE[0] };
        PlayerUpdateHook::_Update = vtbl.write_vfunc(PLAYER_UPDATE, PlayerUpdateHook::Update);
        FindFeetOfSkyrim();
        logger::info("[MenuPose] ready{}.", fosEnabled ? ", with Feet of Skyrim off in menus" : "");
    }

    bool Active() { return active; }

    void Begin(std::string_view menuName)
    {
        if (active || !Settings::values.separatePose) {
            return;
        }
        UseItemHook::Install();
        auto* player     = RE::PlayerCharacter::GetSingleton();
        auto* middleHigh = MiddleHigh(player);
        auto* current3D  = player ? player->Get3D() : nullptr;
        if (!middleHigh || !current3D || !middleHigh->animationGraphManager || Casting(player)) {
            return;
        }
        world          = middleHigh->animationGraphManager;
        worldSinks     = PluginSinks(world);
        world3D[0]     = player->Get3D1(false);
        world3D[1]     = player->Get3D1(true);
        locationAtOpen = player->GetPosition();
        gearAtOpen     = GearOf(player);

        auto*      holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
        const bool kept   = standIn && standIn3D == current3D && standInGear == gearAtOpen;
        if (kept) {
            static REL::Relocation<Install_t> install{ INSTALL };
            install(holder, standIn);
        } else {
            standIn.reset();
            // by hand, as the engine would tear down the old manager, which has to come back as caught
            middleHigh->animationGraphManager.reset();
            middleHigh->animationVariableCache = nullptr;
            static REL::Relocation<BuildGraphs_t> build{ BUILD_GRAPHS };
            build(player);
            standIn         = middleHigh->animationGraphManager;
            standIn3D       = current3D;
            standInSneaking = false;
        }
        if (!middleHigh->animationGraphManager || middleHigh->animationGraphManager == world) {
            logger::error("[MenuPose] no stand-in graph came back in {}, so the player keeps their own.", menuName);
            PutBackByHand(middleHigh, world);
            world.reset();
            worldSinks.clear();
            standIn.reset();
            return;
        }
        CarryWeaponGraphs(player, world, standIn);
        active      = true;
        speedAtOpen = middleHigh->currentMovementSpeed;
        MatchActive(player, world->GetRuntimeData().activeGraph);
        Quiet(player);
        MatchSneak(player, standInSneaking);
        MatchWeapon(player);
        Hold();
    }

    void End()
    {
        if (!active) {
            return;
        }
        active           = false;
        ReleaseFeetOfSkyrim();
        auto* player     = RE::PlayerCharacter::GetSingleton();
        auto* middleHigh = MiddleHigh(player);
        if (!world || !middleHigh) {
            world.reset();
            return;
        }
        RestoreWeapon(player);
        if (player->data.location != locationAtOpen) {
            player->data.location = locationAtOpen;
            player->Update3DPosition(true);
        }
        middleHigh->currentMovementSpeed = speedAtOpen;

        // a 3D rebuilt in the menu leaves the parked graph on a skeleton that's gone, so the world gets a fresh one then too
        const Gear now     = GearOf(player);
        const bool rebuilt = player->Get3D1(false) != world3D[0] || player->Get3D1(true) != world3D[1];
        standInGear        = now;
        if ((now != gearAtOpen || rebuilt) && Rebuild(player, middleHigh)) {
            Rejoin(player);
            world.reset();
            standIn.reset();
            standIn3D       = nullptr;
            drawnAtOpen     = false;
            finishedSheathe = false;
            return;
        }

        auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
        static REL::Relocation<Install_t> install{ INSTALL };
        if (!install(holder, world) || middleHigh->animationGraphManager != world) {
            logger::warn("[MenuPose] the engine didn't take the world graph back, so it went back by hand.");
            PutBackByHand(middleHigh, world);
        }
        CarryWeaponGraphs(player, standIn, world);
        // the parked graph is bound to the skeleton it was built on, so a 3D rebuilt in the menu needs it bound again
        if (player->Get3D1(false) != world3D[0] || player->Get3D1(true) != world3D[1]) {
            static REL::Relocation<BindTo3D_t> bind{ BIND_TO_3D };
            const bool bound = bind(holder);
            logger::warn("[MenuPose] the player's 3D was rebuilt in the menu, world graph bound again ({}).", bound);
        }
        MatchActive(player, standIn->GetRuntimeData().activeGraph);
        Rejoin(player);
        world.reset();
        if (drawnAtOpen || finishedSheathe) {
            standIn.reset();
            standIn3D       = nullptr;
            drawnAtOpen     = false;
            finishedSheathe = false;
        }
    }

    // held at a speed of 0, so the camera's turn reads them as stopped
    void Hold()
    {
        if (!active) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (auto* middleHigh = MiddleHigh(player)) {
            middleHigh->currentMovementSpeed = 0.0f;
        }
        auto* root = player ? player->Get3D(false) : nullptr;
        if (!root) {
            return;
        }
        const auto& at = root->local.translate;
        if (player->data.location != locationAtOpen || std::abs(at.x - locationAtOpen.x) > 0.01f ||
            std::abs(at.y - locationAtOpen.y) > 0.01f || std::abs(at.z - locationAtOpen.z) > 0.01f) {
            player->data.location = locationAtOpen;
            player->Update3DPosition(true);
        }
    }

    void Reset()
    {
        // the world graph back first, so the load tears down what it built. the stand-in goes with its skeleton
        ReleaseFeetOfSkyrim();
        if (active) {
            active = false;
            if (auto* middleHigh = MiddleHigh(RE::PlayerCharacter::GetSingleton()); middleHigh && world) {
                auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(RE::PlayerCharacter::GetSingleton());
                static REL::Relocation<Install_t> install{ INSTALL };
                if (!install(holder, world) || middleHigh->animationGraphManager != world) {
                    PutBackByHand(middleHigh, world);
                }
            }
            world.reset();
        }
        worldSinks.clear();
        standIn.reset();
        standIn3D   = nullptr;
        drawnAtOpen = false;
    }
}
