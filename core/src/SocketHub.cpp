#include "coop/SocketHub.h"

#include <algorithm>
#include <cstring>

namespace coop {

namespace {

constexpr size_t c_MaxQueued = 4096; // datagrams per port between two ticks, at most

struct Datagram {
    Endpoint from;
    std::vector<uint8_t> data;
};

} // namespace

struct SocketHub::State {
    struct Port {
        std::vector<Endpoint> peers; // who this port's session plays with (a guest, and the address it came back from)
        std::deque<Datagram> inbox;
        double lastHeard = -1.0;
        bool taken = false;
    };

    std::unique_ptr<IDatagramSocket> socket;
    std::vector<Port> ports;

    int PortOf(const Endpoint& p_From) const {
        for (size_t i = 0; i < ports.size(); ++i)
            if (std::find(ports[i].peers.begin(), ports[i].peers.end(), p_From) != ports[i].peers.end())
                return static_cast<int>(i);

        return -1;
    }

    size_t PortForNewcomer() const {
        for (size_t i = 0; i < ports.size(); ++i)
            if (ports[i].peers.empty())
                return i;

        size_t s_Best = 0;

        for (size_t i = 1; i < ports.size(); ++i)
            if (ports[i].lastHeard < ports[s_Best].lastHeard)
                s_Best = i;

        return s_Best;
    }
};

namespace {

class HubPort final : public IDatagramSocket {
public:
    HubPort(std::shared_ptr<SocketHub::State> p_State, size_t p_Index) : m_State(std::move(p_State)), m_Index(p_Index) {}

    bool SendTo(const Endpoint& p_To, const uint8_t* p_Data, size_t p_Size) override {
        return m_State->socket && m_State->socket->SendTo(p_To, p_Data, p_Size);
    }

    int RecvFrom(Endpoint& p_From, uint8_t* p_Buffer, size_t p_Capacity) override {
        auto& s_Inbox = m_State->ports[m_Index].inbox;

        if (s_Inbox.empty())
            return -1;

        Datagram s_Datagram = std::move(s_Inbox.front());
        s_Inbox.pop_front();

        const size_t s_Size = std::min(p_Capacity, s_Datagram.data.size());

        if (s_Size > 0)
            std::memcpy(p_Buffer, s_Datagram.data.data(), s_Size);

        p_From = s_Datagram.from;
        return static_cast<int>(s_Size);
    }

private:
    std::shared_ptr<SocketHub::State> m_State;
    size_t m_Index;
};

} // namespace

SocketHub::SocketHub(std::unique_ptr<IDatagramSocket> p_Socket, size_t p_Ports) : m_State(std::make_shared<State>()) {
    m_State->socket = std::move(p_Socket);
    m_State->ports.resize(std::max<size_t>(1, p_Ports));
}

SocketHub::~SocketHub() = default;

size_t SocketHub::Ports() const {
    return m_State->ports.size();
}

std::unique_ptr<IDatagramSocket> SocketHub::TakePort(size_t p_Index) {
    if (p_Index >= m_State->ports.size() || m_State->ports[p_Index].taken)
        return nullptr;

    m_State->ports[p_Index].taken = true;
    return std::make_unique<HubPort>(m_State, p_Index);
}

void SocketHub::Pump(double p_Now) {
    if (!m_State->socket)
        return;

    uint8_t s_Buffer[2048];
    Endpoint s_From;

    for (int s_Guard = 0; s_Guard < 4096; ++s_Guard) {
        const int s_Size = m_State->socket->RecvFrom(s_From, s_Buffer, sizeof(s_Buffer));

        if (s_Size < 0)
            break;

        int s_Port = m_State->PortOf(s_From);

        if (s_Port < 0) {
            s_Port = static_cast<int>(m_State->PortForNewcomer());
            m_State->ports[s_Port].peers.push_back(s_From);
        }

        auto& s_Target = m_State->ports[s_Port];
        s_Target.lastHeard = p_Now;

        if (s_Target.inbox.size() < c_MaxQueued)
            s_Target.inbox.push_back({ s_From, std::vector<uint8_t>(s_Buffer, s_Buffer + s_Size) });
    }
}

void SocketHub::Release(size_t p_Index) {
    if (p_Index < m_State->ports.size()) {
        m_State->ports[p_Index].peers.clear();
        m_State->ports[p_Index].lastHeard = -1.0;
    }
}

bool SocketHub::Bound(size_t p_Index) const {
    return p_Index < m_State->ports.size() && !m_State->ports[p_Index].peers.empty();
}

} // namespace coop
