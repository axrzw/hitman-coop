#include "coop/Party.h"

#include <algorithm>

namespace coop {

Party::Party(IGameWorld& p_World, SessionConfig p_Config, size_t p_MaxGuests) :
    m_World(p_World), m_Config(std::move(p_Config)), m_MaxGuests(std::clamp<size_t>(p_MaxGuests, 1, 3)) {
    // A session from the start (as the mod had): its status reads idle until hosting or joining.
    m_Session = std::make_unique<Session>(m_World, m_Config);
}

Party::~Party() = default;

void Party::Host(std::unique_ptr<IDatagramSocket> p_Socket) {
    m_Hosting = true;

    if (m_MaxGuests <= 1) {
        m_Session->Host(std::move(p_Socket));
        return;
    }

    m_Session.reset();
    m_Hub = std::make_unique<PlayerHub>(m_World, m_Config, m_MaxGuests);
    m_Hub->Host(std::move(p_Socket));
}

void Party::Join(std::unique_ptr<IDatagramSocket> p_Socket, const Endpoint& p_Host, double p_Now) {
    m_Hosting = false;
    m_Session->Join(std::move(p_Socket), p_Host, p_Now);
}

void Party::Leave(const std::string& p_Reason, double p_Now) {
    if (m_Hub)
        m_Hub->Leave(p_Reason, p_Now);
    else
        m_Session->Leave(p_Reason, p_Now);
}

void Party::KickPeer(const std::string& p_Reason, double p_Now) {
    if (m_Hub)
        m_Hub->Kick(Main(), p_Reason, p_Now);
    else
        m_Session->KickPeer(p_Reason, p_Now);
}

void Party::KickGuest(size_t p_Index, const std::string& p_Reason, double p_Now) {
    if (m_Hub)
        m_Hub->Kick(p_Index, p_Reason, p_Now);
    else if (p_Index == 0)
        m_Session->KickPeer(p_Reason, p_Now);
}

void Party::Tick(double p_Now, float p_Dt) {
    if (!m_Hub) {
        m_Session->Tick(p_Now, p_Dt);
        return;
    }

    // The mod's tuning (set through Config() each frame) to every guest's session; what each
    // session was made with stays (its "full" message, say).
    for (size_t i = 0; i < m_Hub->MaxGuests(); ++i) {
        SessionConfig& s_Config = m_Hub->At(i).Config();
        std::string s_Full = std::move(s_Config.fullMessage);
        s_Config = m_Config;
        s_Config.fullMessage = std::move(s_Full);
    }

    m_Hub->Tick(p_Now, p_Dt);
}

void Party::OnLocalSceneLoaded() {
    m_Hub ? m_Hub->OnLocalSceneLoaded() : m_Session->OnLocalSceneLoaded();
}

void Party::OnLocalSceneUnloaded() {
    m_Hub ? m_Hub->OnLocalSceneUnloaded() : m_Session->OnLocalSceneUnloaded();
}

void Party::SendMissionEvent(const std::string& p_Name, const std::string& p_Json) {
    m_Hub ? m_Hub->SendMissionEvent(p_Name, p_Json) : m_Session->SendMissionEvent(p_Name, p_Json);
}

void Party::SendChat(const std::string& p_Text, bool p_Quick) {
    m_Hub ? m_Hub->SendChat(p_Text, p_Quick) : m_Session->SendChat(p_Text, p_Quick);
}

void Party::SendMark(uint64_t p_Id, const Vec3& p_Pos, uint8_t p_Kind) {
    m_Hub ? m_Hub->SendMark(p_Id, p_Pos, p_Kind) : m_Session->SendMark(p_Id, p_Pos, p_Kind);
}

void Party::NotifyBusy(double p_Now, uint16_t p_Seconds, uint8_t p_Stage, const std::string& p_Scene) {
    m_Hub ? m_Hub->NotifyBusy(p_Now, p_Seconds, p_Stage, p_Scene) : m_Session->NotifyBusy(p_Now, p_Seconds, p_Stage, p_Scene);
}

void Party::SetLocalPlayerState(const MsgPlayerState& p_State) {
    m_Hub ? m_Hub->SetLocalPlayerState(p_State) : m_Session->SetLocalPlayerState(p_State);
}

void Party::OnLocalRestart(const std::string& p_Scene) {
    m_Hub ? m_Hub->OnLocalRestart(p_Scene) : m_Session->OnLocalRestart(p_Scene);
}

void Party::ClaimNpc(uint64_t p_Id, double p_Now, double p_Seconds, const char* p_Why) {
    m_Hub ? m_Hub->ClaimNpc(p_Id, p_Now, p_Seconds, p_Why) : m_Session->ClaimNpc(p_Id, p_Now, p_Seconds, p_Why);
}

bool Party::GetHostScene(SceneDesc& p_Out) const {
    return m_Session && m_Session->GetHostScene(p_Out);
}

bool Party::RedirectFor(const SceneDesc& p_Loading, SceneDesc& p_Out) const {
    return m_Session && m_Session->RedirectFor(p_Loading, p_Out);
}

void Party::GetHostNpcs(std::vector<NpcState>& p_Out) const {
    if (m_Session)
        m_Session->GetHostNpcs(p_Out);
}

size_t Party::Main() const {
    return m_Hub ? m_Hub->MainGuest() : 0;
}

SessionStatus Party::Status() const {
    if (!m_Hub)
        return m_Session->Status();

    SessionStatus s_Status = m_Hub->At(Main()).Status();

    // Synced with anyone counts as playing together (the HUD, the busy notices).
    for (size_t i = 0; i < m_Hub->MaxGuests() && !s_Status.synced; ++i)
        s_Status.synced = m_Hub->At(i).Synced();

    return s_Status;
}

bool Party::Active() const {
    return m_Hub ? m_Hub->Active() : m_Session->Active();
}

bool Party::Synced() const {
    if (!m_Hub)
        return m_Session->Synced();

    for (size_t i = 0; i < m_Hub->MaxGuests(); ++i)
        if (m_Hub->At(i).Synced())
            return true;

    return false;
}

SessionConfig& Party::Config() {
    return m_Hub ? m_Config : m_Session->Config();
}

std::vector<Party::Player> Party::Players() const {
    std::vector<Player> s_Out;

    if (m_Hub) {
        for (size_t i = 0; i < m_Hub->MaxGuests(); ++i) {
            const SessionStatus s_Status = m_Hub->At(i).Status();

            if (s_Status.state == SessionState::Connected)
                s_Out.push_back({ i, s_Status.peerName, m_Hub->At(i).Synced(), s_Status.stats.pingMs, m_Hub->At(i).PeerSeesOthers() });
        }

        return s_Out;
    }

    const SessionStatus s_Status = m_Session->Status();

    if (s_Status.state != SessionState::Connected)
        return s_Out;

    s_Out.push_back({ 0, s_Status.peerName, m_Session->Synced(), s_Status.stats.pingMs, true });

    if (s_Status.role == SessionRole::Client)
        for (const std::string& s_Name : m_Session->OtherPlayers())
            s_Out.push_back({ 0, s_Name, true, 0.0, true });

    return s_Out;
}

} // namespace coop
