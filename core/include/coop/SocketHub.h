#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "Socket.h"

namespace coop {

// One socket shared by several host sessions, one session per guest (games of three or four).
// Every guest's datagrams go to the session that plays with that guest; a datagram from someone
// new goes to the first session without a guest, or, when every session has one, to the session
// whose guest has been silent the longest (it decides: a guest back from a new address replaces
// a silent one there, anyone else is told the game is full).
//
// The sessions don't know about each other: each one sees a socket of its own (a port), so a
// session plays with its guest exactly as in a game of two.
class SocketHub {
public:
    SocketHub(std::unique_ptr<IDatagramSocket> p_Socket, size_t p_Ports);
    ~SocketHub();

    SocketHub(const SocketHub&) = delete;
    SocketHub& operator=(const SocketHub&) = delete;

    size_t Ports() const;

    // The socket of port p_Index, for Session::Host (once per port).
    std::unique_ptr<IDatagramSocket> TakePort(size_t p_Index);

    // Reads every waiting datagram and queues it for its port. Call once before ticking the sessions.
    void Pump(double p_Now);

    // The session on this port has no guest any more (it is listening again): forget who it played with.
    void Release(size_t p_Index);
    bool Bound(size_t p_Index) const;

    struct State;

private:
    std::shared_ptr<State> m_State;
};

} // namespace coop
