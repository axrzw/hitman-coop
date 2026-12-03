#pragma once

#include <memory>
#include <string>
#include <vector>

#include "PlayerHub.h"
#include "Session.h"

namespace coop {

// What the mod plays through: a Session (joining, or hosting a game of two, exactly as before) or,
// hosting a game of three or four, a PlayerHub. The same calls as Session's, so the mod doesn't
// care which; Status() is the main guest's (the one shown as the partner), Players() everyone's.
class Party {
public:
    // p_MaxGuests: how many may join when hosting (1: a game of two, a plain Session).
    Party(IGameWorld& p_World, SessionConfig p_Config, size_t p_MaxGuests = 1);
    ~Party();

    Party(const Party&) = delete;
    Party& operator=(const Party&) = delete;

    void Host(std::unique_ptr<IDatagramSocket> p_Socket);
    void Join(std::unique_ptr<IDatagramSocket> p_Socket, const Endpoint& p_Host, double p_Now);
    void Leave(const std::string& p_Reason, double p_Now);
    // Host: sends the main guest away (KickGuest: any of them).
    void KickPeer(const std::string& p_Reason, double p_Now);
    void KickGuest(size_t p_Index, const std::string& p_Reason, double p_Now);

    void Tick(double p_Now, float p_Dt);
    void OnLocalSceneLoaded();
    void OnLocalSceneUnloaded();
    void SendMissionEvent(const std::string& p_Name, const std::string& p_Json);
    void SendChat(const std::string& p_Text, bool p_Quick = false);
    void SendMark(uint64_t p_Id, const Vec3& p_Pos, uint8_t p_Kind = MarkKind_Normal);
    void NotifyBusy(double p_Now, uint16_t p_Seconds, uint8_t p_Stage = LoadStage_Loading, const std::string& p_Scene = {});
    void SetLocalPlayerState(const MsgPlayerState& p_State);
    void OnLocalRestart(const std::string& p_Scene);
    void ClaimNpc(uint64_t p_Id, double p_Now, double p_Seconds = 3.0, const char* p_Why = "hit by our 47");

    bool GetHostScene(SceneDesc& p_Out) const;
    bool RedirectFor(const SceneDesc& p_Loading, SceneDesc& p_Out) const;
    void GetHostNpcs(std::vector<NpcState>& p_Out) const;

    SessionStatus Status() const;
    bool Active() const;
    bool Synced() const;
    // Tuning the mod sets each frame (NPC rates and so on): applied to every guest's session.
    SessionConfig& Config();

    struct Player {
        size_t index = 0;   // KickGuest's
        std::string name;
        bool synced = false;
        double pingMs = 0.0;
        bool seesOthers = true; // their mod shows the other guests
    };
    // Host: the guests in the game. Client: the host, then the other guests heard of.
    std::vector<Player> Players() const;
    size_t MaxGuests() const { return m_Hub ? m_Hub->MaxGuests() : 1; }
    bool Hosting() const { return m_Hosting; }

private:
    size_t Main() const; // the hub's main guest

    IGameWorld& m_World;
    SessionConfig m_Config;
    size_t m_MaxGuests;
    bool m_Hosting = false;
    std::unique_ptr<Session> m_Session;
    std::unique_ptr<PlayerHub> m_Hub;
};

} // namespace coop
