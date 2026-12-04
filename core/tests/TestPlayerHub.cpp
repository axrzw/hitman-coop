#include <cmath>
#include <memory>
#include <vector>

#include "FakeWorld.h"
#include "SimNetwork.h"
#include "TestFramework.h"
#include "coop/Party.h"
#include "coop/PlayerHub.h"
#include "coop/Session.h"

using namespace coop;

namespace {

const SceneDesc c_PhMiami { "assembly:/_pro/scenes/missions/miami/scene_flamingo.entity",
    { "assembly:/_pro/scenes/missions/miami/mission_flamingo.brick" }, "flamingo" };
const Endpoint c_PhHostEp { 0x0A000001, kDefaultPort };

Endpoint PhGuestEp(int i) {
    return { 0x0A000020u + static_cast<uint32_t>(i), static_cast<uint16_t>(51000 + i) };
}

SessionConfig Named(const char* p_Name) {
    SessionConfig c;
    c.playerName = p_Name;
    return c;
}

// A host running a PlayerHub over one game (hostWorld), and guests.
struct Group {
    Group(uint32_t p_Seed, size_t p_MaxGuests) :
        net(SimNetwork::Create(p_Seed)), hostWorld("host"), hub(hostWorld, Named("Host"), p_MaxGuests) {
        hub.Host(net->Open(c_PhHostEp));
    }

    Session& AddGuest(const char* p_Name, const char* p_ModVersion = nullptr) {
        const int s_Index = static_cast<int>(guests.size());
        worlds.push_back(std::make_unique<FakeWorld>(p_Name));
        SessionConfig s_Config = Named(p_Name);

        if (p_ModVersion)
            s_Config.modVersion = p_ModVersion;

        guests.push_back(std::make_unique<Session>(*worlds.back(), s_Config));
        guests.back()->Join(net->Open(PhGuestEp(s_Index)), c_PhHostEp, t);
        return *guests.back();
    }

    void HostLoads(int npcs) {
        hostWorld.LoadScene(c_PhMiami, npcs, 0.f);
        hub.OnLocalSceneLoaded();
    }

    void GuestLoads(size_t i, int npcs, float phase = 0.f) {
        worlds[i]->LoadScene(c_PhMiami, npcs, phase);
        guests[i]->OnLocalSceneLoaded();
    }

    void Step(double p_Seconds) {
        const double s_End = t + p_Seconds;

        while (t < s_End) {
            t += dt;
            net->SetTime(t);
            hostWorld.StepNpcs(static_cast<float>(dt));

            for (auto& w : worlds) w->StepNpcs(static_cast<float>(dt));
            if (onStep) onStep(t);

            hub.Tick(t, static_cast<float>(dt));

            for (auto& g : guests) if (g) g->Tick(t, static_cast<float>(dt));
        }
    }

    bool AllSynced() const {
        for (const auto& g : guests)
            if (g && !g->Synced()) return false;

        return true;
    }

    // Guests whose game runs this NPC (alive there and not a puppet of the host's stream).
    int RunnersOf(uint64_t p_Id) const {
        int s_Count = 0;

        for (const auto& w : worlds)
            s_Count += w->npcs.count(p_Id) && !w->puppets.count(p_Id) ? 1 : 0;

        return s_Count;
    }

    std::shared_ptr<SimNetwork> net;
    FakeWorld hostWorld;
    PlayerHub hub;
    std::vector<std::unique_ptr<FakeWorld>> worlds;
    std::vector<std::unique_ptr<Session>> guests;
    double t = 0.0;
    double dt = 1.0 / 60.0;
    std::function<void(double)> onStep;
};

bool HasNoteContaining(const FakeWorld& w, const std::string& p_Text) {
    return std::any_of(w.notes.begin(), w.notes.end(), [&](const std::string& n) { return n.find(p_Text) != std::string::npos; });
}

float Dist(const Vec3& a, const Vec3& b) {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}

} // namespace

// A hub of one is a plain game of two: the same packets, byte for byte, and the same game.
TEST(PlayerHub_OneGuestIsAGameOfTwo) {
    auto s_Run = [](bool p_Hub, uint64_t& p_HostBytes, uint64_t& p_GuestBytes, std::vector<Vec3>& p_GuestNpcs, size_t& p_Owned) {
        auto s_Net = SimNetwork::Create(77);
        FakeWorld s_HostWorld("host"), s_GuestWorld("guest");
        std::unique_ptr<PlayerHub> s_Hub;
        std::unique_ptr<Session> s_Host;

        if (p_Hub) {
            s_Hub = std::make_unique<PlayerHub>(s_HostWorld, Named("Host"), 1);
            s_Hub->Host(s_Net->Open(c_PhHostEp));
        }
        else {
            s_Host = std::make_unique<Session>(s_HostWorld, Named("Host"));
            s_Host->Host(s_Net->Open(c_PhHostEp));
        }

        Session& s_HostSession = p_Hub ? s_Hub->At(0) : *s_Host;
        Session s_Guest(s_GuestWorld, Named("Guest"));
        s_HostWorld.LoadScene(c_PhMiami, 15, 0.f);
        p_Hub ? s_Hub->OnLocalSceneLoaded() : s_Host->OnLocalSceneLoaded();
        s_HostWorld.player.pos = { -100.f, 0.f, -100.f };
        double t = 0.0;
        s_Guest.Join(s_Net->Open(PhGuestEp(0)), c_PhHostEp, t);

        for (int i = 0; i < 60 * 20; ++i) {
            t += 1.0 / 60.0;
            s_Net->SetTime(t);

            if (i == 60) {
                s_GuestWorld.LoadScene(c_PhMiami, 15, 0.5f);
                s_Guest.OnLocalSceneLoaded();
            }

            // The guest walks through the NPCs; the host kills one at 10 s.
            s_GuestWorld.player.pos = { static_cast<float>(i) * 0.12f, 0.f, 40.f };

            if (i == 600) s_HostWorld.KillNpc(0x1003);

            s_HostWorld.StepNpcs(1.f / 60.f);
            s_GuestWorld.StepNpcs(1.f / 60.f);
            p_Hub ? s_Hub->Tick(t, 1.f / 60.f) : s_Host->Tick(t, 1.f / 60.f);
            s_Guest.Tick(t, 1.f / 60.f);
        }

        p_HostBytes = s_HostSession.Status().stats.bytesSent;
        p_GuestBytes = s_Guest.Status().stats.bytesSent;
        p_Owned = s_HostSession.Status().npcsOwnedByClient;
        p_GuestNpcs.clear();

        for (const auto& [s_Id, s_Npc] : s_GuestWorld.npcs)
            p_GuestNpcs.push_back(s_Npc.xf.pos);
    };

    uint64_t s_HostA = 0, s_GuestA = 0, s_HostB = 0, s_GuestB = 0;
    std::vector<Vec3> s_NpcsA, s_NpcsB;
    size_t s_OwnedA = 0, s_OwnedB = 0;
    s_Run(false, s_HostA, s_GuestA, s_NpcsA, s_OwnedA);
    s_Run(true, s_HostB, s_GuestB, s_NpcsB, s_OwnedB);

    CHECK_MSG(s_HostA == s_HostB, "host sent %llu vs %llu bytes", (unsigned long long)s_HostA, (unsigned long long)s_HostB);
    CHECK_MSG(s_GuestA == s_GuestB, "guest sent %llu vs %llu bytes", (unsigned long long)s_GuestA, (unsigned long long)s_GuestB);
    CHECK(s_OwnedA == s_OwnedB);
    CHECK(s_OwnedA > 0); // the guest did run some NPCs: the handover was exercised
    REQUIRE(s_NpcsA.size() == s_NpcsB.size());

    for (size_t i = 0; i < s_NpcsA.size(); ++i)
        CHECK(Dist(s_NpcsA[i], s_NpcsB[i]) < 1e-4f);
}

TEST(PlayerHub_ThreeGuestsAllPlay) {
    Group g(41, 3);
    g.HostLoads(10);
    g.AddGuest("A");
    g.AddGuest("B");
    g.AddGuest("C");
    g.Step(1.0);

    for (size_t i = 0; i < 3; ++i)
        g.GuestLoads(i, 10, 0.3f * static_cast<float>(i + 1));

    g.Step(3.0);
    REQUIRE(g.AllSynced());
    CHECK(g.hub.Guests() == 3);

    // The host sees all three: one as the partner's stand-in, two as the others'.
    CHECK(g.hostWorld.remoteShown);
    CHECK(g.hostWorld.others.size() == 2);

    // Every guest's NPCs follow the host's.
    for (size_t i = 0; i < 3; ++i)
        for (const auto& [s_Id, s_Npc] : g.hostWorld.npcs)
            CHECK_MSG(Dist(g.worlds[i]->npcs[s_Id].xf.pos, s_Npc.xf.pos) < 1.5f, "guest %zu npc %llx", i, (unsigned long long)s_Id);
}

// Two guests at the same NPCs, far from the host: one game runs each NPC, never two, and the
// other guest sees it move as that game has it.
TEST(PlayerHub_OneGameRunsEachNpc) {
    Group g(42, 2);
    g.HostLoads(10);
    g.hostWorld.player.pos = { -300.f, 0.f, -300.f };
    g.AddGuest("A");
    g.AddGuest("B");
    g.Step(1.0);
    g.GuestLoads(0, 10, 1.0f);
    g.GuestLoads(1, 10, 2.0f);
    g.worlds[0]->player.pos = { 80.f, 0.f, 40.f };   // NPC 0x1007's circle
    g.worlds[1]->player.pos = { 84.f, 0.f, 42.f };

    int s_Doubles = 0;
    g.onStep = [&](double) {
        for (const auto& [s_Id, s_Npc] : g.hostWorld.npcs)
            s_Doubles += g.RunnersOf(s_Id) > 1 && g.t > 4.0 ? 1 : 0;
    };
    g.Step(20.0);
    REQUIRE(g.AllSynced());

    CHECK_MSG(s_Doubles == 0, "%d NPC-frames run by two guests", s_Doubles);
    CHECK(g.RunnersOf(0x1007) == 1);
    CHECK(g.hostWorld.puppets.count(0x1007));

    // Whoever runs it, the other guest and the host have it where that game has it.
    const FakeWorld& s_Runner = !g.worlds[0]->puppets.count(0x1007) ? *g.worlds[0] : *g.worlds[1];
    const FakeWorld& s_Other = &s_Runner == g.worlds[0].get() ? *g.worlds[1] : *g.worlds[0];
    CHECK_MSG(Dist(s_Runner.npcs.at(0x1007).xf.pos, s_Other.npcs.at(0x1007).xf.pos) < 2.5f, "%.2f m",
        Dist(s_Runner.npcs.at(0x1007).xf.pos, s_Other.npcs.at(0x1007).xf.pos));
}

TEST(PlayerHub_AKillReachesEveryone) {
    Group g(43, 3);
    g.HostLoads(10);
    for (const char* n : { "A", "B", "C" }) g.AddGuest(n);
    g.Step(1.0);
    for (size_t i = 0; i < 3; ++i) g.GuestLoads(i, 10);
    g.Step(3.0);
    REQUIRE(g.AllSynced());

    // Guest A kills an NPC the host runs.
    g.worlds[0]->KillNpc(0x1002);
    g.Step(3.0);

    CHECK(!g.hostWorld.npcs[0x1002].Alive());
    CHECK(!g.worlds[1]->npcs[0x1002].Alive());
    CHECK(!g.worlds[2]->npcs[0x1002].Alive());

    // And a knock-out by B.
    g.worlds[1]->KnockOutNpc(0x1004);
    g.Step(3.0);
    CHECK(g.hostWorld.knockOuts[0x1004] >= 1);
    CHECK(g.worlds[0]->knockOuts[0x1004] >= 1);
    CHECK(g.worlds[2]->knockOuts[0x1004] >= 1);
}

TEST(PlayerHub_ChatAlertsPauseAndItemsReachEveryone) {
    Group g(44, 3);
    g.HostLoads(10);
    for (const char* n : { "A", "B", "C" }) g.AddGuest(n);
    g.Step(1.0);
    for (size_t i = 0; i < 3; ++i) g.GuestLoads(i, 10);
    g.Step(3.0);
    REQUIRE(g.AllSynced());

    g.guests[0]->SendChat("hello");
    g.worlds[0]->alerts = { { 0x1001, 4 } };
    g.worlds[0]->itemChanges.push_back({ 0xBEEF, ItemFlag_Taken, {} });
    g.Step(1.0);

    auto s_Said = [](const FakeWorld& w, const std::string& p) {
        return std::any_of(w.chat.begin(), w.chat.end(), [&](const std::string& l) { return l.find(p) != std::string::npos; });
    };
    CHECK(s_Said(g.hostWorld, "A: hello"));
    CHECK(s_Said(*g.worlds[1], "A: hello"));
    CHECK(s_Said(*g.worlds[2], "A: hello"));
    CHECK(!s_Said(*g.worlds[0], "hello")); // not echoed back

    auto s_Alerted = [](const FakeWorld& w) {
        return std::any_of(w.peerAlerts.begin(), w.peerAlerts.end(), [](const NpcAlert& a) { return a.id == 0x1001 && a.tension == 4; });
    };
    CHECK(s_Alerted(g.hostWorld));
    CHECK(s_Alerted(*g.worlds[1]));
    CHECK(s_Alerted(*g.worlds[2]));

    auto s_Took = [](const FakeWorld& w) {
        return std::any_of(w.peerItems.begin(), w.peerItems.end(), [](const ItemChange& c) { return c.id == 0xBEEF && c.Taken(); });
    };
    CHECK(s_Took(g.hostWorld));
    CHECK(s_Took(*g.worlds[1]));
    CHECK(s_Took(*g.worlds[2]));
    CHECK(!s_Took(*g.worlds[0]));

    // A pauses: everyone is held.
    g.worlds[0]->paused = true;
    g.Step(1.0);
    CHECK(g.hostWorld.heldPaused);
    CHECK(g.worlds[1]->heldPaused);
    CHECK(g.worlds[2]->heldPaused);
    g.worlds[0]->paused = false;
    g.Step(1.0);
    CHECK(!g.hostWorld.heldPaused);
    CHECK(!g.worlds[1]->heldPaused);
}

TEST(PlayerHub_ALateGuestGetsWhatHappened) {
    Group g(45, 3);
    g.HostLoads(10);
    g.AddGuest("A");
    g.Step(1.0);
    g.GuestLoads(0, 10);
    g.Step(3.0);
    REQUIRE(g.AllSynced());

    g.worlds[0]->itemChanges.push_back({ 0xD00D, ItemFlag_Taken, {} });
    g.hostWorld.itemChanges.push_back({ 0xF00D, ItemFlag_Taken, {} });
    g.Step(1.0);

    g.AddGuest("B");
    g.Step(1.0);
    g.GuestLoads(1, 10);
    g.Step(3.0);
    REQUIRE(g.AllSynced());

    auto s_Took = [](const FakeWorld& w, uint64_t id) {
        return std::any_of(w.peerItems.begin(), w.peerItems.end(), [&](const ItemChange& c) { return c.id == id && c.Taken(); });
    };
    CHECK(s_Took(*g.worlds[1], 0xD00D));
    CHECK(s_Took(*g.worlds[1], 0xF00D));
}

TEST(PlayerHub_ALeavingGuestLeavesTheOthersPlaying) {
    Group g(46, 3);
    g.HostLoads(10);
    for (const char* n : { "A", "B", "C" }) g.AddGuest(n);
    g.Step(1.0);
    for (size_t i = 0; i < 3; ++i) g.GuestLoads(i, 10);
    g.Step(3.0);
    REQUIRE(g.AllSynced());

    g.guests[1]->Leave("bye", g.t);
    g.Step(2.0);

    CHECK(g.hub.Guests() == 2);
    CHECK(g.guests[0]->Synced());
    CHECK(g.guests[2]->Synced());

    // A new one takes the free place.
    g.guests[1].reset();
    Session& s_D = g.AddGuest("D");
    g.Step(1.0);
    g.GuestLoads(3, 10);
    g.Step(3.0);
    CHECK_MSG(s_D.Synced(), "D: %s / %s", SessionStateName(s_D.Status().state), s_D.Status().message.c_str());
    CHECK(g.hub.Guests() == 3);
}

// Three guests on a bad link (60-140 ms, 5% loss) walking through the NPCs for a minute: still one
// game per NPC, everyone in sync, and a guest cut off for 15 s is told, while the others play on.
TEST(PlayerHub_ThreeGuestsOnABadLink) {
    Group g(47, 3);
    g.net->config.minLatency = 0.06;
    g.net->config.maxLatency = 0.14;
    g.net->config.loss = 0.05;
    g.HostLoads(15);
    g.hostWorld.player.pos = { 0.f, 0.f, 0.f };
    for (const char* n : { "A", "B", "C" }) g.AddGuest(n);
    g.Step(2.0);
    for (size_t i = 0; i < 3; ++i) g.GuestLoads(i, 15, 0.7f * static_cast<float>(i + 1));

    int s_Doubles = 0;
    g.onStep = [&](double t) {
        // A and B walk the same way through the NPCs, C the other way.
        const float s_X = static_cast<float>(std::fmod(t * 2.0, 200.0));
        g.worlds[0]->player.pos = { s_X, 0.f, 40.f };
        g.worlds[1]->player.pos = { s_X + 3.f, 0.f, 42.f };
        g.worlds[2]->player.pos = { 200.f - s_X, 0.f, 80.f };

        if (t > 6.0)
            for (const auto& [s_Id, s_Npc] : g.hostWorld.npcs)
                s_Doubles += g.RunnersOf(s_Id) > 1 ? 1 : 0;
    };
    g.Step(60.0);
    REQUIRE(g.AllSynced());
    CHECK_MSG(s_Doubles == 0, "%d NPC-frames run by two guests", s_Doubles);

    size_t s_Owned = 0;
    for (size_t i = 0; i < 3; ++i) s_Owned += g.hub.At(i).Status().npcsOwnedByClient;
    CHECK(s_Owned > 0);

    // Every guest has every NPC about where the game that runs it has it.
    for (const auto& [s_Id, s_Npc] : g.hostWorld.npcs) {
        for (size_t i = 0; i < 3; ++i) {
            for (size_t j = i + 1; j < 3; ++j) {
                const float d = Dist(g.worlds[i]->npcs[s_Id].xf.pos, g.worlds[j]->npcs[s_Id].xf.pos);
                CHECK_MSG(d < 3.f, "npc %llx: guests %zu and %zu %.2f m apart", (unsigned long long)s_Id, i, j, d);
            }
        }
    }

    // C's link goes down for 15 s: C is told, A and B play on.
    g.net->config.loss = 0.0;
    bool s_Cut = true;
    g.onStep = [&](double) {};
    auto s_Socket = std::move(g.guests[2]);
    const double s_CutAt = g.t;
    while (g.t < s_CutAt + 15.0) {
        g.t += g.dt;
        g.net->SetTime(g.t);
        g.hostWorld.StepNpcs(static_cast<float>(g.dt));
        for (auto& w : g.worlds) w->StepNpcs(static_cast<float>(g.dt));
        g.hub.Tick(g.t, static_cast<float>(g.dt));
        g.guests[0]->Tick(g.t, static_cast<float>(g.dt));
        g.guests[1]->Tick(g.t, static_cast<float>(g.dt));
        if (!s_Cut) s_Socket->Tick(g.t, static_cast<float>(g.dt));
    }
    CHECK(g.guests[0]->Synced());
    CHECK(g.guests[1]->Synced());
    CHECK(g.hub.Guests() == 2);
    // Back after the cut: C's game finds the host gone, and C joins again.
    g.guests[2] = std::move(s_Socket);
    g.Step(12.0);
    CHECK_MSG(g.guests[2]->Status().lostConnection, "%s", g.guests[2]->Status().message.c_str());

    g.worlds[2] = std::make_unique<FakeWorld>("C2");
    g.guests[2] = std::make_unique<Session>(*g.worlds[2], Named("C"));
    g.guests[2]->Join(g.net->Open(PhGuestEp(7)), c_PhHostEp, g.t);
    g.Step(1.0);
    g.GuestLoads(2, 15);
    g.Step(3.0);
    CHECK(g.AllSynced());
    CHECK(g.hub.Guests() == 3);
}

// A game of two: the guest's game stalls 15 s (the host drops it), then runs again. It used to
// stay "connected" to a host that no longer played with it; now it reconnects by itself.
TEST(Session_StalledGuestFindsItWasDropped) {
    auto s_Net = SimNetwork::Create(5);
    FakeWorld s_HostWorld("host"), s_GuestWorld("guest");
    Session s_Host(s_HostWorld, Named("Host")), s_Guest(s_GuestWorld, Named("Guest"));
    s_Host.Host(s_Net->Open(c_PhHostEp));
    s_HostWorld.LoadScene(c_PhMiami, 5, 0.f);
    s_Host.OnLocalSceneLoaded();
    double t = 0.0;
    s_Guest.Join(s_Net->Open(PhGuestEp(0)), c_PhHostEp, t);
    auto s_Run = [&](double secs, bool guest) {
        for (double e = t + secs; t < e;) {
            t += 1.0 / 60.0;
            s_Net->SetTime(t);
            s_Host.Tick(t, 1.f / 60.f);
            if (guest) s_Guest.Tick(t, 1.f / 60.f);
        }
    };
    s_Run(1.0, true);
    s_GuestWorld.LoadScene(c_PhMiami, 5, 0.f);
    s_Guest.OnLocalSceneLoaded();
    s_Run(3.0, true);
    REQUIRE(s_Guest.Synced());
    s_Run(15.0, false);
    s_Run(15.0, true);
    CHECK_MSG(s_Guest.Status().lostConnection, "guest: %s, %s", SessionStateName(s_Guest.Status().state), s_Guest.Status().message.c_str());
    CHECK(!s_Guest.Synced());
    CHECK(s_Host.Status().state == SessionState::Listening);
}

namespace {

struct ThreeUp {
    explicit ThreeUp(uint32_t p_Seed, const char* p_OldModFor = nullptr, const char* p_OldModVersion = "0.15.0") : g(p_Seed, 3) {
        g.HostLoads(10);
        g.hostWorld.player.pos = { 0.f, 0.f, 0.f };

        // p_OldModFor is on the upstream mod (0.15.0): no games of three or four.
        for (const char* n : { "A", "B", "C" })
            g.AddGuest(n, p_OldModFor && std::string(n) == p_OldModFor ? p_OldModVersion : nullptr);

        const std::vector<int16_t> s_Skeleton { -1, 0, 1, 2 };
        Pose s_Pose;
        s_Pose.rotations.resize(4);

        for (size_t i = 0; i < 3; ++i) {
            g.worlds[i]->outfit = { "guest-outfit-" + std::to_string(i), static_cast<int32_t>(i), 0 };
            g.worlds[i]->skeleton = s_Skeleton;
            g.worlds[i]->pose = s_Pose;
            g.worlds[i]->player.pos = { 10.f * static_cast<float>(i + 1), 0.f, 5.f };
        }

        g.Step(1.0);

        for (size_t i = 0; i < 3; ++i)
            g.GuestLoads(i, 10);

        g.Step(3.0);
    }

    Group g;
};

} // namespace

TEST(PlayerHub_GuestsSeeEachOther) {
    ThreeUp u(51);
    Group& g = u.g;
    REQUIRE(g.AllSynced());

    for (size_t i = 0; i < 3; ++i) {
        const FakeWorld& w = *g.worlds[i];
        CHECK_MSG(w.others.size() == 2, "guest %zu sees %zu others", i, w.others.size());
        CHECK(g.guests[i]->OtherPlayers().size() == 2);
        CHECK(w.otherOutfits.size() == 2);
        CHECK(w.otherSkeletons.size() == 2);
        CHECK(!w.otherPoses.empty());

        // Each other guest stands where they are.
        for (size_t j = 0; j < 3; ++j) {
            if (j == i)
                continue;

            const Vec3 s_Real = g.worlds[j]->player.pos;
            const bool s_Found = std::any_of(w.others.begin(), w.others.end(), [&](const auto& e) { return Dist(e.second.pos, s_Real) < 0.05f; });
            CHECK_MSG(s_Found, "guest %zu doesn't see guest %zu where it stands", i, j);

            const std::string s_Outfit = "guest-outfit-" + std::to_string(j);
            CHECK(std::any_of(w.otherOutfits.begin(), w.otherOutfits.end(), [&](const auto& e) { return e.second.repositoryId == s_Outfit; }));
        }
    }

    CHECK(HasNoteContaining(*g.worlds[0], "B is in the game too"));
}

TEST(PlayerHub_AWalkingGuestIsSeenALittleLater) {
    ThreeUp u(52);
    Group& g = u.g;
    REQUIRE(g.AllSynced());

    // A walks at 3 m/s (a brisk walk; 47 runs at about 5): how far behind does B see A?
    std::vector<std::pair<double, Vec3>> s_Path;
    double s_WorstLag = 0.0, s_SumLag = 0.0;
    int s_Samples = 0;
    float s_WorstGap = 0.f;
    g.onStep = [&](double t) {
        g.worlds[0]->player.pos = { 10.f + static_cast<float>(std::fmod(t, 40.0)) * 3.f, 0.f, 5.f };
        s_Path.push_back({ t, g.worlds[0]->player.pos });
    };
    g.Step(30.0);

    // (A short walk back to the start every 40 s is left out by sampling 6-29 s.)
    const FakeWorld& b = *g.worlds[1];
    REQUIRE(!b.others.empty());
    g.onStep = [&](double t) {
        g.worlds[0]->player.pos = { 10.f + static_cast<float>(std::fmod(t, 40.0)) * 3.f, 0.f, 5.f };
        s_Path.push_back({ t, g.worlds[0]->player.pos });

        // Where B shows A, and when A was there.
        for (const auto& [v, xf] : b.others) {
            if (std::fabs(xf.pos.z - 5.f) > 0.1f || xf.pos.x < 15.f || xf.pos.x > 125.f)
                continue;

            const double s_WasAt = (xf.pos.x - 10.f) / 3.f + std::floor(t / 40.0) * 40.0;
            const double s_Lag = t - s_WasAt;

            if (s_Lag < 0.0 || s_Lag > 5.0)
                continue;

            s_WorstLag = std::max(s_WorstLag, s_Lag);
            s_SumLag += s_Lag;
            ++s_Samples;
            s_WorstGap = std::max(s_WorstGap, static_cast<float>(s_Lag * 3.0));
        }
    };
    g.Step(8.0);

    REQUIRE(s_Samples > 100);
    const double s_Mean = s_SumLag / s_Samples;
    std::printf("    guest to guest, through the host: %.0f ms behind on average, %.0f ms at worst\n", s_Mean * 1000.0, s_WorstLag * 1000.0);
    CHECK(s_Mean < 0.45);
    CHECK(s_WorstLag < 0.7);
}

TEST(PlayerHub_ALeavingGuestIsGoneForTheOthers) {
    ThreeUp u(53);
    Group& g = u.g;
    REQUIRE(g.AllSynced());

    g.guests[1]->Leave("bye", g.t);
    g.Step(1.0);

    CHECK(g.worlds[0]->others.size() == 1);
    CHECK(g.worlds[2]->others.size() == 1);
    CHECK(HasNoteContaining(*g.worlds[0], "B left"));
    CHECK(g.guests[0]->OtherPlayers().size() == 1);
}

// A guest on the upstream mod (0.15.0) still plays: as a game of two with the host, told there is
// more, and never sent what its mod can't read (a malformed packet would be dropped whole).
TEST(PlayerHub_AnOldModGuestStillPlays) {
    ThreeUp u(54, "C");
    Group& g = u.g;
    REQUIRE(g.AllSynced());

    CHECK(g.worlds[2]->others.empty());
    CHECK(g.guests[2]->Status().stats.packetsMalformed == 0);
    CHECK(std::any_of(g.worlds[2]->chat.begin(), g.worlds[2]->chat.end(), [](const std::string& l) { return l.find("Update HITMAN Co-op") != std::string::npos; }));

    // The others still see C.
    CHECK(g.worlds[0]->others.size() == 2);
    CHECK(g.worlds[1]->others.size() == 2);

    g.Step(5.0);
    CHECK(g.guests[2]->Synced());
    CHECK(g.guests[2]->Status().stats.packetsMalformed == 0);
}

// For comparison: the host as a guest sees them (one hop), on the same link.
TEST(PlayerHub_TheHostIsSeenALittleLater) {
    ThreeUp u(55);
    Group& g = u.g;
    REQUIRE(g.AllSynced());
    double s_Sum = 0.0, s_Worst = 0.0;
    int s_Samples = 0;
    g.onStep = [&](double t) {
        g.hostWorld.player.pos = { 10.f + static_cast<float>(std::fmod(t, 40.0)) * 3.f, 0.f, -5.f };
        const Vec3 p = g.worlds[1]->remoteXf.pos;

        if (t > 50.0 && std::fabs(p.z + 5.f) < 0.1f && p.x > 15.f && p.x < 125.f) {
            const double s_Lag = t - ((p.x - 10.f) / 3.f + std::floor(t / 40.0) * 40.0);

            if (s_Lag >= 0.0 && s_Lag < 5.0) {
                s_Sum += s_Lag;
                s_Worst = std::max(s_Worst, s_Lag);
                ++s_Samples;
            }
        }
    };
    g.Step(78.0);
    REQUIRE(s_Samples > 100);
    std::printf("    host to guest, direct: %.0f ms behind on average, %.0f ms at worst\n", s_Sum / s_Samples * 1000.0, s_Worst * 1000.0);
}

TEST(Party_HostsThreeAndPassesTheModsTuningOn) {
    auto s_Net = SimNetwork::Create(61);
    FakeWorld s_HostWorld("host");
    coop::Party s_Party(s_HostWorld, Named("Host"), 3);
    s_Party.Host(s_Net->Open(c_PhHostEp));
    s_HostWorld.LoadScene(c_PhMiami, 8, 0.f);
    s_Party.OnLocalSceneLoaded();
    CHECK(s_Party.Status().state == SessionState::Listening);

    std::vector<std::unique_ptr<FakeWorld>> s_Worlds;
    std::vector<std::unique_ptr<Session>> s_Guests;
    double t = 0.0;

    for (int i = 0; i < 3; ++i) {
        s_Worlds.push_back(std::make_unique<FakeWorld>("g"));
        s_Guests.push_back(std::make_unique<Session>(*s_Worlds.back(), Named(i == 0 ? "A" : i == 1 ? "B" : "C")));
        s_Guests.back()->Join(s_Net->Open(PhGuestEp(10 + i)), c_PhHostEp, t);
    }

    for (int f = 0; f < 60 * 5; ++f) {
        t += 1.0 / 60.0;
        s_Net->SetTime(t);

        if (f == 60)
            for (auto& w : s_Worlds) w->LoadScene(c_PhMiami, 8, 0.f);
        if (f == 60)
            for (auto& g : s_Guests) g->OnLocalSceneLoaded();

        s_Party.Config().npcInterval = 1.0 / 20.0; // as the mod does, every frame
        s_Party.Tick(t, 1.f / 60.f);

        for (auto& g : s_Guests) g->Tick(t, 1.f / 60.f);
    }

    CHECK(s_Party.Synced());
    CHECK(s_Party.Players().size() == 3);
    CHECK(s_Party.Status().state == SessionState::Connected);
    CHECK(s_Party.MaxGuests() == 3);

    for (auto& g : s_Guests) {
        CHECK(g->Synced());
        CHECK(g->OtherPlayers().size() == 2);
    }

    // Kick one: the others stay.
    s_Party.KickGuest(s_Party.Players()[1].index, "bye", t);
    for (int f = 0; f < 60; ++f) {
        t += 1.0 / 60.0;
        s_Net->SetTime(t);
        s_Party.Tick(t, 1.f / 60.f);
        for (auto& g : s_Guests) g->Tick(t, 1.f / 60.f);
    }
    CHECK(s_Party.Players().size() == 2);
}

TEST(Party_OfOneIsAPlainSession) {
    auto s_Net = SimNetwork::Create(62);
    FakeWorld s_HostWorld("host"), s_GuestWorld("guest");
    coop::Party s_Party(s_HostWorld, Named("Host"), 1);
    s_Party.Host(s_Net->Open(c_PhHostEp));
    CHECK(s_Party.MaxGuests() == 1);
    coop::Party s_Guest(s_GuestWorld, Named("Guest"));
    double t = 0.0;
    s_Guest.Join(s_Net->Open(PhGuestEp(20)), c_PhHostEp, t);

    for (int f = 0; f < 60; ++f) {
        t += 1.0 / 60.0;
        s_Net->SetTime(t);
        s_Party.Tick(t, 1.f / 60.f);
        s_Guest.Tick(t, 1.f / 60.f);
    }

    CHECK(s_Party.Status().peerName == "Guest");
    CHECK(s_Guest.Status().peerName == "Host");
    CHECK(s_Guest.Players().size() == 1);
}

// Room for three, one in: the host's log reads as in a game of two (no guest numbers); with a
// second guest the lines say whose they are.
TEST(PlayerHub_OneGuestLogsAsAGameOfTwo) {
    Group g(7, 3);
    g.HostLoads(6);
    g.AddGuest("A");
    g.GuestLoads(0, 6);
    g.Step(8.0);
    CHECK(g.AllSynced());
    const auto s_Has = [&](const char* p_Text) {
        return std::any_of(g.hostWorld.logLines.begin(), g.hostWorld.logLines.end(),
            [&](const std::string& l) { return l.find(p_Text) != std::string::npos; });
    };
    CHECK(s_Has("sync: together in the mission"));
    CHECK(!s_Has("[1]"));

    g.AddGuest("B");
    g.GuestLoads(1, 6);
    g.Step(8.0);
    CHECK(g.AllSynced());
    CHECK(s_Has("sync: [2] together in the mission"));
}

// Several guests: one restarting (or loading a save, the same to the mod) goes back alone and joins
// the game again; the host and the others play on. With one guest it restarts the host as before.
TEST(PlayerHub_AGuestsRestartTakesOnlyThem) {
    Group g(11, 3);
    g.HostLoads(6);
    for (const char* n : { "A", "B", "C" }) g.AddGuest(n);
    for (size_t i = 0; i < 3; ++i) g.GuestLoads(i, 6, 0.2f * static_cast<float>(i));
    g.Step(10.0);
    CHECK(g.AllSynced());

    // A's game restarts: the mod tells the host, and A's own scene clears and loads again.
    g.guests[0]->OnLocalRestart(g.worlds[0]->CurrentScene().scene);
    g.guests[0]->OnLocalSceneUnloaded();
    g.Step(0.5);
    g.GuestLoads(0, 6);
    g.Step(10.0);
    CHECK(g.hostWorld.restarts == 0);
    CHECK(g.worlds[1]->restarts == 0);
    CHECK(g.worlds[2]->restarts == 0);
    CHECK(g.AllSynced());
    CHECK(HasNoteContaining(g.hostWorld, "only their game went back"));
    CHECK(std::any_of(g.worlds[1]->chat.begin(), g.worlds[1]->chat.end(),
        [](const std::string& c) { return c.find("A restarted or loaded a save") != std::string::npos; }));
}

TEST(PlayerHub_OneGuestsRestartRestartsTheHost) {
    Group g(12, 3);
    g.HostLoads(6);
    g.AddGuest("A");
    g.GuestLoads(0, 6);
    g.Step(8.0);
    CHECK(g.AllSynced());
    g.guests[0]->OnLocalRestart(g.worlds[0]->CurrentScene().scene);
    g.Step(1.0);
    CHECK(g.hostWorld.restarts == 1);
}

// The partner's stand-in's guest leaves: the next guest moves into it, in their own outfit, and
// becomes the one the status speaks of (name, what they hold), not a guest with no stand-in there.
TEST(PlayerHub_TheNextGuestTakesThePartnersStandIn) {
    ThreeUp u(57);
    Group& g = u.g;
    REQUIRE(g.AllSynced());

    const size_t s_Main = g.hub.MainGuest();
    const std::string s_Leaver = g.hub.At(s_Main).Status().peerName;
    REQUIRE(s_Leaver.size() == 1);
    g.guests[static_cast<size_t>(s_Leaver[0] - 'A')]->Leave("bye", g.t);
    g.Step(2.0);

    const size_t s_Next = g.hub.MainGuest();
    const std::string s_Name = g.hub.At(s_Next).Status().peerName;
    CHECK(s_Next != s_Main);
    CHECK(g.hub.At(s_Next).Status().state == SessionState::Connected);
    CHECK(s_Name.size() == 1 && s_Name != s_Leaver);
    CHECK(g.hostWorld.remoteShown);
    CHECK(s_Name.size() == 1 && g.hostWorld.remoteOutfit.repositoryId == "guest-outfit-" + std::to_string(s_Name[0] - 'A'));
    CHECK(g.hostWorld.others.size() == 1);
}

// A guest chokes or drags an NPC: every game holds that NPC the same way (the host's, and the other
// guests'), or it walked on there while choked and its body lay somewhere else on every screen.
TEST(PlayerHub_AGuestsVictimIsHeldInEveryGame) {
    ThreeUp u(58);
    Group& g = u.g;
    REQUIRE(g.AllSynced());

    for (size_t c = 0; c < 3; ++c) {
        FakeWorld& s_Chokes = *g.worlds[c];
        s_Chokes.victim = { 5, { { 11.f, 0.f, 5.f } }, {}, NpcFlag_Alive };
        s_Chokes.victim.pose.rotations.resize(4);
        g.Step(2.0);

        CHECK(g.hostWorld.HoldsForSomeone(5));

        for (size_t o = 0; o < 3; ++o)
            if (o != c)
                CHECK(g.worlds[o]->otherVictims.size() == 1 && g.worlds[o]->otherVictims.begin()->second.id == 5);

        // Let go: let go everywhere.
        s_Chokes.victim = {};
        g.Step(2.0);
        CHECK(!g.hostWorld.HoldsForSomeone(5));

        for (size_t o = 0; o < 3; ++o)
            CHECK(g.worlds[o]->otherVictims.empty());
    }

    // The host's own victim stays the guests' partner's victim, as in a game of two.
    g.hostWorld.victim = { 6, { { 1.f, 0.f, 0.f } }, {}, NpcFlag_Alive };
    g.hostWorld.victim.pose.rotations.resize(4);
    g.Step(2.0);

    for (size_t o = 0; o < 3; ++o)
        CHECK(g.worlds[o]->remoteVictim.id == 6 && g.worlds[o]->otherVictims.empty());
}

// A guest on the first games-of-four version (+mp1) can't read other players' victims: never sent.
TEST(PlayerHub_AFirstMultiVersionGuestIsNotSentVictims) {
    ThreeUp u(59, "C", "0.15.0+mp1");
    Group& g = u.g;
    REQUIRE(g.AllSynced());

    g.worlds[0]->victim = { 5, { { 11.f, 0.f, 5.f } }, {}, NpcFlag_Alive };
    g.worlds[0]->victim.pose.rotations.resize(4);
    g.Step(3.0);

    CHECK(g.worlds[1]->otherVictims.size() == 1);
    CHECK(g.worlds[2]->otherVictims.empty());
    CHECK(g.worlds[2]->others.size() == 2);
    CHECK(g.guests[2]->Status().stats.packetsMalformed == 0);
    CHECK(g.guests[2]->Synced());
}
