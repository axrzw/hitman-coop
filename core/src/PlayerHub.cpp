#include "coop/PlayerHub.h"

#include <algorithm>
#include <functional>

namespace coop {

namespace {

// A kill this game made for one guest's game counts as "killed here" for the others this long.
constexpr double c_KilledForGuestWindow = 5.0;
// What one guest sees of what another did: at most this many items queued between two ticks.
constexpr size_t c_MaxQueuedItems = 4096;

} // namespace

// One session's view of the host's game. Straight through, except where several guests share it.
class PlayerHub::Slot final : public IGameWorld {
public:
    Slot(PlayerHub& p_Hub, int p_Index) : m_Hub(p_Hub), m_World(p_Hub.m_World), m_Index(p_Index) {}

    // The stand-in this slot's guest is shown as: 0 is the partner's (the game of two), 1, 2... the others'.
    int view = -1;
    bool needsReplay = true;
    std::vector<ItemChange> itemQueue;
    std::vector<NpcAlert> peerAlerts;
    bool partnerPaused = false;
    std::vector<uint64_t> watched;
    bool restartAsked = false;

    // This guest's 47 as it arrived (its own clock), to pass on to the other guests (games of three or four).
    std::vector<std::pair<uint32_t, Transform>> xfIn;
    Pose pose;
    uint32_t poseTimeMs = 0;
    uint32_t posesIn = 0;
    bool poseWaiting = false;
    OutfitDesc outfit;
    std::vector<int16_t> skeleton;
    std::string name;
    uint32_t infoVersion = 0;          // 0: nobody here; bumped when who they are or how they look changes
    std::vector<uint32_t> infoSent;    // the version each other guest has of every slot (index: slot)
    std::string viewName;              // the name the host's game shows over this guest's stand-in
    MsgVictimPose victim;              // the NPC this guest's 47 has, as last shown here
    bool victimWaiting = false;
    double victimSentAt = -100.0;
    bool toldOldMod = false;

    // Logging, scene and our 47: straight through.
    bool LogEnabled(LogLevel p_Level) const override { return m_World.LogEnabled(p_Level); }
    void Log(LogLevel p_Level, const char* p_Category, const std::string& p_Text) override {
        // Numbered only while several guests play: a game of two logs exactly as before (players'
        // and tests' log readers look for those lines).
        if (m_Hub.MultiGuest())
            m_World.Log(p_Level, p_Category, "[" + std::to_string(m_Index + 1) + "] " + p_Text);
        else
            m_World.Log(p_Level, p_Category, p_Text);
    }
    bool IsInScene() const override { return m_World.IsInScene(); }
    SceneDesc CurrentScene() const override { return m_World.CurrentScene(); }
    bool GetLocalAvatar(Transform& p_Out) const override { return m_World.GetLocalAvatar(p_Out); }
    bool GetLocalOutfit(OutfitDesc& p_Out) const override { return m_World.GetLocalOutfit(p_Out); }
    bool GetLocalPose(Pose& p_Out) override { return m_World.GetLocalPose(p_Out); }
    bool GetLocalSkeleton(std::vector<int16_t>& p_Out) override { return m_World.GetLocalSkeleton(p_Out); }
    bool GetLocalVictim(uint64_t& p_Id, Transform& p_Xf, Pose& p_Pose, uint8_t& p_Flags) override {
        return m_World.GetLocalVictim(p_Id, p_Xf, p_Pose, p_Flags);
    }
    void Notify(const std::string& p_Text) override { m_World.Notify(p_Text); }

    // The guest's stand-in.
    void OnPartnerAvatarArrived(uint32_t p_TimeMs, const Transform& p_Xf) override {
        if (m_Hub.m_Sessions.size() > 1 && xfIn.size() < 64)
            xfIn.push_back({ p_TimeMs, p_Xf });
    }
    // Every other pose (15 a second): a pose is the biggest stream, and the stand-ins blend between.
    void OnPartnerPoseArrived(uint32_t p_TimeMs, const Pose& p_Pose) override {
        if (m_Hub.m_Sessions.size() > 1 && (++posesIn % 2) == 0) {
            pose = p_Pose;
            poseTimeMs = p_TimeMs;
            poseWaiting = true;
        }
    }

    void ShowRemoteAvatar(const Transform& p_Xf) override {
        if (view == 0) m_World.ShowRemoteAvatar(p_Xf);
        else if (view > 0) m_World.ShowOtherAvatar(view, p_Xf);
    }
    void HideRemoteAvatar() override {
        if (view == 0) m_World.HideRemoteAvatar();
        else if (view > 0) m_World.HideOtherAvatar(view);
    }
    void SetRemoteOutfit(const OutfitDesc& p_Outfit) override {
        if (outfit != p_Outfit) {
            outfit = p_Outfit;
            ++infoVersion;
        }

        if (view == 0) m_World.SetRemoteOutfit(p_Outfit);
        else if (view > 0) m_World.SetOtherOutfit(view, p_Outfit);
    }
    void SetRemoteSkeleton(const std::vector<int16_t>& p_Parents) override {
        if (skeleton != p_Parents) {
            skeleton = p_Parents;
            ++infoVersion;
        }

        if (view == 0) m_World.SetRemoteSkeleton(p_Parents);
        else if (view > 0) m_World.SetOtherSkeleton(view, p_Parents);
    }
    void ShowRemotePose(const Pose& p_Pose) override {
        if (view == 0) m_World.ShowRemotePose(p_Pose);
        else if (view > 0) m_World.ShowOtherPose(view, p_Pose);
    }
    void ShowRemoteVictim(uint64_t p_Id, const Transform& p_Xf, const Pose& p_Pose, uint8_t p_Flags) override {
        if (view == 0) m_World.ShowRemoteVictim(p_Id, p_Xf, p_Pose, p_Flags);
        else if (view > 0) m_World.ShowOtherVictim(view, p_Id, p_Xf, p_Pose, p_Flags);

        // Passed on to the other guests too (RelayOthers), or only the host saw it: the NPC walked
        // on in their games while this guest choked it.
        victim.id = p_Id;
        victim.xf = p_Xf;
        victim.body.pose = p_Pose;
        victim.flags = p_Flags;
        victimWaiting = true;
    }
    void ReleaseRemoteVictim() override {
        if (view == 0) m_World.ReleaseRemoteVictim();
        else if (view > 0) m_World.ReleaseOtherVictim(view);
    }

    // NPCs: one game runs each. A guest's session never moves or frees another guest's.
    void ListNpcs(std::vector<NpcState>& p_Out) const override { m_World.ListNpcs(p_Out); }
    bool OthersRun(uint64_t p_Id) const {
        const auto s_It = m_Hub.m_NpcRunner.find(p_Id);
        return s_It != m_Hub.m_NpcRunner.end() && s_It->second != m_Index;
    }
    void SetNpcTransform(uint64_t p_Id, const Transform& p_Xf) override {
        if (!OthersRun(p_Id)) m_World.SetNpcTransform(p_Id, p_Xf);
    }
    void SetNpcPuppet(uint64_t p_Id, bool p_Puppet) override {
        if (!OthersRun(p_Id)) m_World.SetNpcPuppet(p_Id, p_Puppet);
    }
    void ShowNpcPose(uint64_t p_Id, const Pose& p_Pose) override {
        if (!OthersRun(p_Id)) m_World.ShowNpcPose(p_Id, p_Pose);
    }
    void ClearNpcPose(uint64_t p_Id) override {
        if (!OthersRun(p_Id)) m_World.ClearNpcPose(p_Id);
    }
    void KillNpc(uint64_t p_Id) override {
        m_Hub.m_KilledForGuest[p_Id] = { m_Hub.m_Now, m_Index };
        m_World.KillNpc(p_Id);
    }
    bool KilledHere(uint64_t p_Id) const override {
        if (m_World.KilledHere(p_Id))
            return true;

        const auto s_It = m_Hub.m_KilledForGuest.find(p_Id);
        return s_It != m_Hub.m_KilledForGuest.end() && s_It->second.slot != m_Index && m_Hub.m_Now - s_It->second.at < c_KilledForGuestWindow;
    }
    void KnockOutNpc(uint64_t p_Id) override { m_World.KnockOutNpc(p_Id); }
    void WatchNpcPoses(const std::vector<uint64_t>& p_Ids) override {
        watched = p_Ids;

        if (m_Hub.MaxGuests() == 1) {
            m_World.WatchNpcPoses(p_Ids);
            return;
        }

        std::vector<uint64_t> s_All;

        for (const auto& s_Slot : m_Hub.m_Slots)
            s_All.insert(s_All.end(), s_Slot->watched.begin(), s_Slot->watched.end());

        std::sort(s_All.begin(), s_All.end());
        s_All.erase(std::unique(s_All.begin(), s_All.end()), s_All.end());
        m_World.WatchNpcPoses(s_All);
    }
    bool GetNpcPose(uint64_t p_Id, Pose& p_Out) override { return m_World.GetNpcPose(p_Id, p_Out); }

    bool PartnerMayRun(uint64_t p_Id) const override { return !OthersRun(p_Id); }
    void OnNpcOwners(const std::vector<NpcOwnership>& p_Changes, bool p_Reset) override {
        auto& s_Runner = m_Hub.m_NpcRunner;

        if (p_Reset)
            std::erase_if(s_Runner, [&](const auto& e) { return e.second == m_Index; });

        for (const auto& s_Change : p_Changes) {
            if (s_Change.owner == NpcOwner_Client) {
                if (!OthersRun(s_Change.id))
                    s_Runner[s_Change.id] = m_Index;
            }
            else if (const auto s_It = s_Runner.find(s_Change.id); s_It != s_Runner.end() && s_It->second == m_Index) {
                s_Runner.erase(s_It);
            }
        }
    }

    // Items: the host's own changes and every other guest's, as if they were the host's.
    void CollectItemChanges(std::vector<ItemChange>& p_Out) override {
        if (needsReplay) {
            needsReplay = false;
            itemQueue.clear();

            for (const auto& [s_Id, s_Record] : m_Hub.m_Items)
                if (s_Record.from != m_Index)
                    p_Out.push_back(s_Record.change);

            return;
        }

        p_Out.insert(p_Out.end(), itemQueue.begin(), itemQueue.end());
        itemQueue.clear();
    }
    void ApplyPeerItem(const ItemChange& p_Change) override {
        m_World.ApplyPeerItem(p_Change);
        m_Hub.m_Items[p_Change.id] = { p_Change, m_Index };

        for (const auto& s_Slot : m_Hub.m_Slots)
            if (s_Slot.get() != this && !s_Slot->needsReplay && s_Slot->itemQueue.size() < c_MaxQueuedItems)
                s_Slot->itemQueue.push_back(p_Change);
    }
    void ResetItems() override {
        needsReplay = true;
        itemQueue.clear();

        // What this guest held comes back here only while no other guest plays: the others still
        // see the host's game as it is.
        bool s_OthersPlay = false;

        for (size_t i = 0; i < m_Hub.m_Sessions.size(); ++i)
            s_OthersPlay |= static_cast<int>(i) != m_Index && m_Hub.m_Sessions[i]->Synced();

        if (s_OthersPlay)
            return;

        m_World.ResetItems();
        std::erase_if(m_Hub.m_Items, [&](const auto& e) { return e.second.from >= 0; });
    }

    // Alerts: what the host's game came to, and what the other guests' games did.
    void CollectAlerts(std::vector<NpcAlert>& p_Out) override {
        m_World.CollectAlerts(p_Out);

        for (const auto& s_Slot : m_Hub.m_Slots) {
            if (s_Slot.get() == this)
                continue;

            for (const auto& s_Alert : s_Slot->peerAlerts) {
                if (p_Out.size() >= kMaxAlerts)
                    return;

                auto s_It = std::find_if(p_Out.begin(), p_Out.end(), [&](const NpcAlert& a) { return a.id == s_Alert.id; });

                if (s_It == p_Out.end())
                    p_Out.push_back(s_Alert);
                else
                    s_It->tension = std::max(s_It->tension, s_Alert.tension);
            }
        }
    }
    void ApplyPeerAlerts(const std::vector<NpcAlert>& p_Alerts) override {
        peerAlerts = p_Alerts;
        m_Hub.ApplyAlertUnion();
    }

    // Pause: anyone's pause holds everyone.
    bool IsLocallyPaused() const override {
        if (m_World.IsLocallyPaused())
            return true;

        for (const auto& s_Slot : m_Hub.m_Slots)
            if (s_Slot.get() != this && s_Slot->partnerPaused)
                return true;

        return false;
    }
    void SetPartnerPaused(bool p_Paused) override {
        partnerPaused = p_Paused;
        m_Hub.ApplyPauseUnion();
    }
    void RestartMission() override {
        m_World.RestartMission();
        restartAsked = true;
    }
    // With several guests, one who restarts or loads a save goes back alone: the host's game (and
    // so everyone else's) plays on, and theirs joins it again like a guest coming in late. Only
    // the host's own restart restarts everyone. With one guest: a game of two, as before.
    bool AcceptPartnerRestart() override {
        if (!m_Hub.MultiGuest())
            return true;

        const std::string s_Line = m_Hub.NameOf(m_Index) + " restarted or loaded a save: only their game went back, the rest of you play on.";
        m_World.Notify(s_Line);
        m_Hub.Forward(m_Index, [&](Session& s) { s.SendChat(s_Line, false); });
        return false;
    }

    void OnPeerMissionEvent(const std::string& p_Name, const std::string& p_Json) override {
        m_World.OnPeerMissionEvent(p_Name, p_Json);
        m_Hub.Forward(m_Index, [&](Session& s) { s.SendMissionEvent(p_Name, p_Json); });
    }
    void OnPeerChat(const std::string& p_Text, bool p_Quick) override {
        if (!m_Hub.MultiGuest()) {
            m_World.OnPeerChat(p_Text, p_Quick);
            return;
        }

        const std::string s_Line = m_Hub.NameOf(m_Index) + ": " + p_Text;
        m_World.OnPeerChat(s_Line, false);
        m_Hub.Forward(m_Index, [&](Session& s) { s.SendChat(s_Line, false); });
    }
    void OnPeerMark(uint64_t p_Id, const Vec3& p_Pos, uint8_t p_Kind) override {
        m_World.OnPeerMark(p_Id, p_Pos, p_Kind);
        m_Hub.Forward(m_Index, [&](Session& s) { s.SendMark(p_Id, p_Pos, p_Kind); });
    }

private:
    PlayerHub& m_Hub;
    IGameWorld& m_World;
    int m_Index;
};

PlayerHub::PlayerHub(IGameWorld& p_World, SessionConfig p_Config, size_t p_MaxGuests) : m_World(p_World), m_Config(std::move(p_Config)) {
    const size_t s_Count = std::clamp<size_t>(p_MaxGuests, 1, 3);

    if (s_Count > 1)
        m_Config.fullMessage = "This game is full (" + std::to_string(s_Count + 1) + " players).";

    for (size_t i = 0; i < s_Count; ++i) {
        m_Slots.push_back(std::make_unique<Slot>(*this, static_cast<int>(i)));
        m_Sessions.push_back(std::make_unique<Session>(*m_Slots.back(), m_Config));
    }
}

PlayerHub::~PlayerHub() = default;

void PlayerHub::Host(std::unique_ptr<IDatagramSocket> p_Socket) {
    m_Hub = std::make_unique<SocketHub>(std::move(p_Socket), m_Sessions.size());

    for (size_t i = 0; i < m_Sessions.size(); ++i)
        m_Sessions[i]->Host(m_Hub->TakePort(i));
}

void PlayerHub::Leave(const std::string& p_Reason, double p_Now) {
    for (auto& s_Session : m_Sessions)
        s_Session->Leave(p_Reason, p_Now);

    m_NpcRunner.clear();
    m_Items.clear();
}

void PlayerHub::Kick(size_t p_Guest, const std::string& p_Reason, double p_Now) {
    if (p_Guest < m_Sessions.size())
        m_Sessions[p_Guest]->KickPeer(p_Reason, p_Now);
}

size_t PlayerHub::Guests() const {
    size_t s_Count = 0;

    for (const auto& s_Session : m_Sessions)
        s_Count += s_Session->Status().state == SessionState::Connected ? 1 : 0;

    return s_Count;
}

size_t PlayerHub::MainGuest() const {
    for (size_t i = 0; i < m_Slots.size(); ++i)
        if (m_Slots[i]->view == 0)
            return i;

    return 0;
}

bool PlayerHub::MultiGuest() const {
    return Guests() > 1;
}

std::string PlayerHub::NameOf(int p_Slot) const {
    const std::string s_Name = m_Sessions[static_cast<size_t>(p_Slot)]->Status().peerName;
    return s_Name.empty() ? "Player " + std::to_string(p_Slot + 2) : s_Name;
}

void PlayerHub::Forward(int p_From, const std::function<void(Session&)>& p_Do) {
    for (size_t i = 0; i < m_Sessions.size(); ++i)
        if (static_cast<int>(i) != p_From && m_Sessions[i]->Status().state == SessionState::Connected)
            p_Do(*m_Sessions[i]);
}

void PlayerHub::ApplyAlertUnion() {
    if (m_Slots.size() == 1) {
        m_World.ApplyPeerAlerts(m_Slots[0]->peerAlerts);
        return;
    }

    std::vector<NpcAlert> s_All;

    for (const auto& s_Slot : m_Slots) {
        for (const auto& s_Alert : s_Slot->peerAlerts) {
            auto s_It = std::find_if(s_All.begin(), s_All.end(), [&](const NpcAlert& a) { return a.id == s_Alert.id; });

            if (s_It == s_All.end())
                s_All.push_back(s_Alert);
            else
                s_It->tension = std::max(s_It->tension, s_Alert.tension);
        }
    }

    m_World.ApplyPeerAlerts(s_All);
}

void PlayerHub::ApplyPauseUnion() {
    bool s_Any = false;

    for (const auto& s_Slot : m_Slots)
        s_Any |= s_Slot->partnerPaused;

    m_World.SetPartnerPaused(s_Any);
}

void PlayerHub::Tick(double p_Now, float p_Dt) {
    m_Now = p_Now;

    if (m_Hub)
        m_Hub->Pump(p_Now);

    // Items our own player moved, once a tick for everyone (the game hands each change out once).
    bool s_AnySynced = false;

    for (const auto& s_Session : m_Sessions)
        s_AnySynced |= s_Session->Synced();

    if (s_AnySynced) {
        m_HostItems.clear();
        m_World.CollectItemChanges(m_HostItems);

        for (const auto& s_Change : m_HostItems) {
            m_Items[s_Change.id] = { s_Change, -1 };

            for (const auto& s_Slot : m_Slots)
                if (!s_Slot->needsReplay && s_Slot->itemQueue.size() < c_MaxQueuedItems)
                    s_Slot->itemQueue.push_back(s_Change);
        }
    }

    // The partner's stand-in (view 0) free while another guest plays (its guest left): the next
    // guest moves into it, in their own outfit and skeleton. Left empty, the status the mod shows on
    // that stand-in (name, what they hold) came from a guest with no stand-in there.
    if (std::none_of(m_Slots.begin(), m_Slots.end(), [](const auto& o) { return o->view == 0; })) {
        Slot* s_Next = nullptr;

        for (size_t i = 0; i < m_Slots.size(); ++i)
            if (m_Slots[i]->view > 0 && m_Sessions[i]->Status().state == SessionState::Connected && (!s_Next || m_Slots[i]->view < s_Next->view))
                s_Next = m_Slots[i].get();

        if (s_Next) {
            m_World.HideOtherAvatar(s_Next->view);
            s_Next->view = 0;
            s_Next->viewName.clear();

            if (!s_Next->skeleton.empty())
                m_World.SetRemoteSkeleton(s_Next->skeleton);

            if (s_Next->outfit != OutfitDesc {})
                m_World.SetRemoteOutfit(s_Next->outfit);
        }
    }

    for (size_t i = 0; i < m_Sessions.size(); ++i) {
        Slot& s_Slot = *m_Slots[i];
        Session& s_Session = *m_Sessions[i];

        // A stand-in for each guest in the game: the first gets the partner's (as in a game of two).
        if (s_Slot.view < 0 && s_Session.Status().state == SessionState::Connected) {
            for (int v = 0; v < static_cast<int>(m_Slots.size()) && s_Slot.view < 0; ++v) {
                const bool s_Used = std::any_of(m_Slots.begin(), m_Slots.end(), [&](const auto& o) { return o->view == v; });

                if (!s_Used)
                    s_Slot.view = v;
            }
        }

        s_Session.Tick(p_Now, p_Dt);

        // The name over an extra stand-in (the partner's comes with the session's status).
        if (s_Slot.view > 0 && s_Session.Status().state == SessionState::Connected) {
            if (const std::string s_Name = NameOf(static_cast<int>(i)); s_Name != s_Slot.viewName) {
                s_Slot.viewName = s_Name;
                m_World.SetOtherName(s_Slot.view, s_Name);
            }
        }

        // Unsynced, this guest gets everything again once back.
        if (!s_Session.Synced())
            s_Slot.needsReplay = true;

        if (s_Slot.restartAsked) {
            s_Slot.restartAsked = false;
            const std::string s_Scene = m_World.CurrentScene().scene;
            Forward(static_cast<int>(i), [&](Session& s) { s.OnLocalRestart(s_Scene); });
        }

        if (s_Session.Status().state == SessionState::Listening) {
            if (m_Hub)
                m_Hub->Release(i);

            if (s_Slot.view >= 0) {
                s_Slot.HideRemoteAvatar();
                s_Slot.view = -1;
                s_Slot.viewName.clear();
            }

            if (!s_Slot.peerAlerts.empty()) {
                s_Slot.peerAlerts.clear();
                ApplyAlertUnion();
            }

            if (s_Slot.partnerPaused) {
                s_Slot.partnerPaused = false;
                ApplyPauseUnion();
            }

            std::erase_if(m_NpcRunner, [&](const auto& e) { return e.second == static_cast<int>(i); });
        }
    }

    if (m_Sessions.size() > 1)
        RelayOthers(p_Now);

    std::erase_if(m_KilledForGuest, [&](const auto& e) { return p_Now - e.second.at > c_KilledForGuestWindow; });
}

// Each guest's 47, as shown here, to the other guests whose mod shows them (games of three or four).
void PlayerHub::RelayOthers(double p_Now) {
    const size_t s_Count = m_Sessions.size();

    for (size_t s = 0; s < s_Count; ++s) {
        Slot& s_Slot = *m_Slots[s];
        const bool s_Here = m_Sessions[s]->Status().state == SessionState::Connected;

        if (s_Here) {
            const std::string s_Name = NameOf(static_cast<int>(s));

            if (s_Slot.infoVersion == 0 || s_Name != s_Slot.name) {
                s_Slot.name = s_Name;
                ++s_Slot.infoVersion;
            }
        }
        else if (s_Slot.infoVersion != 0) {
            s_Slot.infoVersion = 0;
            s_Slot.name.clear();
            s_Slot.outfit = {};
            s_Slot.skeleton.clear();
            s_Slot.xfIn.clear();
            s_Slot.poseWaiting = false;
        }

        s_Slot.infoSent.resize(s_Count, 0);
    }

    // Who they are: on a change, and to a guest that just came (reliable).
    for (size_t t = 0; t < s_Count; ++t) {
        Slot& s_To = *m_Slots[t];
        Session& s_Session = *m_Sessions[t];

        if (s_Session.Status().state != SessionState::Connected) {
            std::fill(s_To.infoSent.begin(), s_To.infoSent.end(), 0u);
            s_To.toldOldMod = false;
            continue;
        }

        if (!s_Session.PeerSeesOthers()) {
            if (!s_To.toldOldMod && Guests() > 1) {
                s_To.toldOldMod = true;
                s_Session.SendChat("There are more players in this game. Update HITMAN Co-op to see them.", false);
            }

            continue;
        }

        for (size_t s = 0; s < s_Count; ++s) {
            if (s == t || s_To.infoSent[s] == m_Slots[s]->infoVersion)
                continue;

            const Slot& s_From = *m_Slots[s];
            MsgOtherInfo s_Info;
            s_Info.player = static_cast<uint8_t>(s + 1);
            s_Info.present = s_From.infoVersion != 0 ? 1 : 0;
            s_Info.name = s_From.name;
            s_Info.outfitRepository = s_From.outfit.repositoryId;
            s_Info.outfitCharset = s_From.outfit.charset;
            s_Info.outfitVariation = s_From.outfit.variation;
            s_Info.skeleton = s_From.skeleton;
            s_Session.SendOtherInfo(s_Info);
            s_To.infoSent[s] = s_From.infoVersion;
        }
    }

    // Where they are and how they stand: passed on as it arrives.
    for (size_t s = 0; s < s_Count; ++s) {
        Slot& s_From = *m_Slots[s];

        for (size_t t = 0; t < s_Count; ++t) {
            if (t == s || s_From.infoVersion == 0)
                continue;

            for (const auto& [s_TimeMs, s_Xf] : s_From.xfIn)
                m_Sessions[t]->SendOtherAvatar(static_cast<uint8_t>(s + 1), s_TimeMs, s_Xf);

            if (s_From.poseWaiting)
                m_Sessions[t]->SendOtherPose(static_cast<uint8_t>(s + 1), s_From.poseTimeMs, s_From.pose);
        }

        // Their victim, at most at the avatar rate (it comes in every frame), on the host's clock.
        if (s_From.victimWaiting && s_From.infoVersion != 0 && p_Now - s_From.victimSentAt >= 1.0 / 30.0 - 1e-6) {
            s_From.victim.body.timeMs = static_cast<uint32_t>(p_Now * 1000.0);
            s_From.victimSentAt = p_Now;

            for (size_t t = 0; t < s_Count; ++t)
                if (t != s)
                    m_Sessions[t]->SendOtherVictim(static_cast<uint8_t>(s + 1), s_From.victim);
        }

        s_From.victimWaiting = false;
        s_From.xfIn.clear();
        s_From.poseWaiting = false;
    }
}

void PlayerHub::OnLocalSceneLoaded() {
    m_Items.clear();
    m_NpcRunner.clear();

    for (auto& s_Slot : m_Slots)
        s_Slot->needsReplay = true;

    for (auto& s_Session : m_Sessions)
        s_Session->OnLocalSceneLoaded();
}

void PlayerHub::OnLocalSceneUnloaded() {
    for (auto& s_Session : m_Sessions)
        s_Session->OnLocalSceneUnloaded();

    m_Items.clear();
    m_NpcRunner.clear();
}

void PlayerHub::SendMissionEvent(const std::string& p_Name, const std::string& p_Json) {
    for (auto& s_Session : m_Sessions)
        s_Session->SendMissionEvent(p_Name, p_Json);
}

void PlayerHub::SendChat(const std::string& p_Text, bool p_Quick) {
    for (auto& s_Session : m_Sessions)
        s_Session->SendChat(p_Text, p_Quick);
}

void PlayerHub::SendMark(uint64_t p_Id, const Vec3& p_Pos, uint8_t p_Kind) {
    for (auto& s_Session : m_Sessions)
        s_Session->SendMark(p_Id, p_Pos, p_Kind);
}

void PlayerHub::NotifyBusy(double p_Now, uint16_t p_Seconds, uint8_t p_Stage, const std::string& p_Scene) {
    for (auto& s_Session : m_Sessions)
        s_Session->NotifyBusy(p_Now, p_Seconds, p_Stage, p_Scene);
}

void PlayerHub::SetLocalPlayerState(const MsgPlayerState& p_State) {
    for (auto& s_Session : m_Sessions)
        s_Session->SetLocalPlayerState(p_State);
}

void PlayerHub::OnLocalRestart(const std::string& p_Scene) {
    for (auto& s_Session : m_Sessions)
        s_Session->OnLocalRestart(p_Scene);
}

void PlayerHub::ClaimNpc(uint64_t p_Id, double p_Now, double p_Seconds, const char* p_Why) {
    for (auto& s_Session : m_Sessions)
        s_Session->ClaimNpc(p_Id, p_Now, p_Seconds, p_Why);
}

} // namespace coop
