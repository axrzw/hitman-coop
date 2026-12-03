#pragma once

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Session.h"
#include "SocketHub.h"

namespace coop {

// The host of a game of three or four: one Session per guest, each playing a game of two with the
// host exactly as before, on one shared socket (SocketHub). The host's own game is where they
// meet: an NPC one guest's game runs moves in the host's game, and the session with another guest
// sends it on from there; a kill or knock-out applied here is seen by every other session.
//
// Each session talks to the host's game through a slot (an IGameWorld of its own) that keeps the
// guests out of each other's way: one game runs an NPC at a time, and alerts, items, pauses,
// restarts, chat and marks of one guest reach everyone.
//
// With one guest (maxGuests 1, or only one joined) everything goes straight through: the session
// is a game of two.
class PlayerHub {
public:
    PlayerHub(IGameWorld& p_World, SessionConfig p_Config, size_t p_MaxGuests);
    ~PlayerHub();

    PlayerHub(const PlayerHub&) = delete;
    PlayerHub& operator=(const PlayerHub&) = delete;

    void Host(std::unique_ptr<IDatagramSocket> p_Socket);
    void Leave(const std::string& p_Reason, double p_Now);
    void Kick(size_t p_Guest, const std::string& p_Reason, double p_Now);

    void Tick(double p_Now, float p_Dt);

    // The same as Session's, for every guest.
    void OnLocalSceneLoaded();
    void OnLocalSceneUnloaded();
    void SendMissionEvent(const std::string& p_Name, const std::string& p_Json);
    void SendChat(const std::string& p_Text, bool p_Quick = false);
    void SendMark(uint64_t p_Id, const Vec3& p_Pos, uint8_t p_Kind = MarkKind_Normal);
    void NotifyBusy(double p_Now, uint16_t p_Seconds, uint8_t p_Stage = LoadStage_Loading, const std::string& p_Scene = {});
    void SetLocalPlayerState(const MsgPlayerState& p_State);
    void OnLocalRestart(const std::string& p_Scene);
    void ClaimNpc(uint64_t p_Id, double p_Now, double p_Seconds = 3.0, const char* p_Why = "hit by our 47");

    size_t MaxGuests() const { return m_Sessions.size(); }
    // Guests in the game (handshake done), and each session (a free one is listening).
    size_t Guests() const;
    Session& At(size_t p_Guest) { return *m_Sessions[p_Guest]; }
    const Session& At(size_t p_Guest) const { return *m_Sessions[p_Guest]; }
    bool Active() const { return !m_Sessions.empty() && m_Sessions[0]->Active(); }
    // The guest shown as the partner (the first in the game), or the first session if none is.
    size_t MainGuest() const;

    class Slot;

private:
    friend class Slot;

    // Shared between the slots.
    struct ItemRecord {
        ItemChange change;
        int from = -1; // the slot whose guest did it, -1: the host
    };

    void Forward(int p_From, const std::function<void(Session&)>& p_Do);
    bool MultiGuest() const; // more than one guest in the game
    std::string NameOf(int p_Slot) const;
    void ApplyAlertUnion();
    void ApplyPauseUnion();
    void RelayOthers(double p_Now);

    IGameWorld& m_World;
    SessionConfig m_Config;
    std::unique_ptr<SocketHub> m_Hub;
    std::vector<std::unique_ptr<Slot>> m_Slots;
    std::vector<std::unique_ptr<Session>> m_Sessions;

    // Which slot's guest runs each NPC (absent: the host).
    std::unordered_map<uint64_t, int> m_NpcRunner;
    // NPCs killed in this game for a guest, a moment ago: for the other guests' sessions it was
    // killed here (the game itself can't tell a kill made for a guest from its own).
    struct KilledFor {
        double at = 0.0;
        int slot = -1;
    };
    std::unordered_map<uint64_t, KilledFor> m_KilledForGuest;
    // Items: the last change of each (doors, bodies, picked up or put back), for a guest who joins later.
    std::unordered_map<uint64_t, ItemRecord> m_Items;
    std::vector<ItemChange> m_HostItems; // collected from the host's game this tick
    bool m_HostItemsCollected = false;
    double m_Now = 0.0;
};

} // namespace coop
