#include <memory>
#include <vector>

#include "FakeWorld.h"
#include "SimNetwork.h"
#include "TestFramework.h"
#include "coop/Session.h"
#include "coop/SocketHub.h"

using namespace coop;

namespace {

const SceneDesc c_HubMiami { "assembly:/_pro/scenes/missions/miami/scene_flamingo.entity",
    { "assembly:/_pro/scenes/missions/miami/mission_flamingo.brick" }, "flamingo" };
const Endpoint c_HubHostEp { 0x0A000001, kDefaultPort };

Endpoint GuestEp(int i) {
    return { 0x0A000010u + static_cast<uint32_t>(i), static_cast<uint16_t>(50000 + i) };
}

// A host with one session per port on a shared socket, and guests joining it. The host's sessions
// each get a world of their own here: what they share is the socket.
struct Party {
    Party(uint32_t p_Seed, size_t p_Ports) : net(SimNetwork::Create(p_Seed)), hub(net->Open(c_HubHostEp), p_Ports) {
        for (size_t i = 0; i < p_Ports; ++i) {
            hostWorlds.push_back(std::make_unique<FakeWorld>("host"));
            SessionConfig c;
            c.playerName = "Host";
            hosts.push_back(std::make_unique<Session>(*hostWorlds.back(), c));
            hosts.back()->Host(hub.TakePort(i));
        }
    }

    Session& AddGuest(const char* p_Name) {
        const int s_Index = static_cast<int>(guests.size());
        guestWorlds.push_back(std::make_unique<FakeWorld>(p_Name));
        SessionConfig c;
        c.playerName = p_Name;
        guests.push_back(std::make_unique<Session>(*guestWorlds.back(), c));
        guests.back()->Join(net->Open(GuestEp(s_Index)), c_HubHostEp, t);
        return *guests.back();
    }

    void HostLoads(int npcs) {
        for (size_t i = 0; i < hosts.size(); ++i) {
            hostWorlds[i]->LoadScene(c_HubMiami, npcs, 0.f);
            hosts[i]->OnLocalSceneLoaded();
        }
    }

    void GuestLoads(size_t i, int npcs) {
        guestWorlds[i]->LoadScene(c_HubMiami, npcs, 0.f);
        guests[i]->OnLocalSceneLoaded();
    }

    void Step(double p_Seconds) {
        const double s_End = t + p_Seconds;

        while (t < s_End) {
            t += dt;
            net->SetTime(t);

            for (auto& w : hostWorlds) w->StepNpcs(static_cast<float>(dt));
            for (auto& w : guestWorlds) w->StepNpcs(static_cast<float>(dt));

            hub.Pump(t);

            for (size_t i = 0; i < hosts.size(); ++i) {
                hosts[i]->Tick(t, static_cast<float>(dt));

                if (hosts[i]->Status().state == SessionState::Listening)
                    hub.Release(i);
            }

            for (auto& g : guests)
                if (g) g->Tick(t, static_cast<float>(dt));
        }
    }

    std::shared_ptr<SimNetwork> net;
    SocketHub hub;
    std::vector<std::unique_ptr<FakeWorld>> hostWorlds, guestWorlds;
    std::vector<std::unique_ptr<Session>> hosts, guests;
    double t = 0.0;
    double dt = 1.0 / 60.0;
};

} // namespace

TEST(SocketHub_OnePortPlaysLikeAPlainSocket) {
    Party p(31, 1);
    p.HostLoads(10);
    p.AddGuest("Guest");
    p.Step(1.0);

    CHECK(p.hosts[0]->Status().state == SessionState::Connected);
    CHECK(p.guests[0]->Status().state == SessionState::Connected);
    CHECK(p.hosts[0]->Status().peerName == "Guest");

    p.GuestLoads(0, 10);
    p.Step(2.0);
    CHECK(p.hosts[0]->Synced() && p.guests[0]->Synced());
    CHECK(p.hostWorlds[0]->remoteShown && p.guestWorlds[0]->remoteShown);
}

TEST(SocketHub_EachGuestGetsASessionOfItsOwn) {
    Party p(32, 3);
    p.HostLoads(10);
    p.AddGuest("A");
    p.AddGuest("B");
    p.AddGuest("C");
    p.Step(1.0);

    for (int i = 0; i < 3; ++i)
        p.GuestLoads(static_cast<size_t>(i), 10);

    p.Step(2.0);

    std::vector<std::string> s_Names;

    for (size_t i = 0; i < 3; ++i) {
        CHECK_MSG(p.hosts[i]->Synced(), "host session %zu", i);
        CHECK_MSG(p.guests[i]->Synced(), "guest %zu", i);
        CHECK(p.hub.Bound(i));
        s_Names.push_back(p.hosts[i]->Status().peerName);
    }

    std::sort(s_Names.begin(), s_Names.end());
    CHECK((s_Names == std::vector<std::string> { "A", "B", "C" }));

    // Each guest sees the host, and NPCs are synced with each one.
    for (size_t i = 0; i < 3; ++i)
        CHECK(p.guestWorlds[i]->remoteShown);
}

TEST(SocketHub_AFullGameTurnsANewcomerAway) {
    Party p(33, 2);
    p.HostLoads(5);
    p.AddGuest("A");
    p.AddGuest("B");
    p.Step(1.0);
    REQUIRE(p.guests[0]->Status().state == SessionState::Connected);
    REQUIRE(p.guests[1]->Status().state == SessionState::Connected);

    Session& s_Late = p.AddGuest("Late");
    p.Step(1.5);

    CHECK(s_Late.Status().state == SessionState::Failed);
    // The two in the game are untouched.
    CHECK(p.guests[0]->Status().state == SessionState::Connected);
    CHECK(p.guests[1]->Status().state == SessionState::Connected);
}

TEST(SocketHub_ALeavingGuestFreesTheirPlace) {
    Party p(34, 2);
    p.HostLoads(5);
    p.AddGuest("A");
    p.AddGuest("B");
    p.Step(1.0);

    p.guests[0]->Leave("bye", p.t);
    p.Step(1.0);

    size_t s_Free = 0;

    for (size_t i = 0; i < 2; ++i)
        s_Free += p.hub.Bound(i) ? 0 : 1;

    CHECK(s_Free == 1);

    Session& s_New = p.AddGuest("C");
    p.Step(1.0);
    CHECK(s_New.Status().state == SessionState::Connected);
    CHECK(p.guests[1]->Status().state == SessionState::Connected);
}

TEST(SocketHub_TurnedAwayThenJoinsWhenThereIsRoom) {
    Party p(35, 2);
    p.HostLoads(5);
    p.AddGuest("A");
    p.AddGuest("B");
    p.Step(1.0);
    p.AddGuest("Late");
    p.Step(1.5);
    REQUIRE(p.guests[2]->Status().state == SessionState::Failed);

    p.guests[0]->Leave("bye", p.t);
    p.Step(1.0);

    // Late tries again from the same address.
    p.guestWorlds[2] = std::make_unique<FakeWorld>("Late");
    SessionConfig c;
    c.playerName = "Late";
    p.guests[2] = std::make_unique<Session>(*p.guestWorlds[2], c);
    p.guests[2]->Join(p.net->Open(GuestEp(2)), c_HubHostEp, p.t);
    p.Step(1.0);
    CHECK_MSG(p.guests[2]->Status().state == SessionState::Connected, "%s", p.guests[2]->Status().message.c_str());
    CHECK(p.guests[1]->Status().state == SessionState::Connected);
}
