// Host regression for the credential boundary; no Android framework needed.
// c++ -std=c++17 -Wall -Wextra -Werror tests/local_sf/binder_identity_test.cpp -o out/binder-identity-test
#include "binder_identity.cpp"
#include <cassert>
#include <initializer_list>

int main() {
    GuestIdentities table = {};
    table.magic = GUEST_IDENTITY_MAGIC;
    identities = &table;
    assert(guest_identity_uid(&table, 0, -1) == -1);
    assert(guest_identity_uid(&table, -1, -1) == -1);
    int slot = guest_identity_add(&table, getpid(), 10007, 10007);
    assert(slot >= 0);
    int sockets[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets));
    uint32_t packet[12] = {48, 1, uint32_t(getpid()), uint32_t(getpid()), getuid()};
    iovec data = {packet, sizeof(packet)};
    msghdr message = {};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    assert(translate(sockets[0], &message, sizeof(packet), true));
    assert(packet[4] == 10007 && packet[3] == uint32_t(getpid()));
    for (uint32_t operation : {2u, 3u}) { // mmap and polling use the same control header.
        packet[1] = operation;
        packet[4] = getuid();
        assert(translate(sockets[0], &message, sizeof(packet), true));
        assert(packet[4] == 10007);
    }
    packet[4] = getuid() + 1;
    assert(!translate(sockets[0], &message, sizeof(packet), true));
    packet[4] = getuid();
    packet[3] = 0;
    assert(!translate(sockets[0], &message, sizeof(packet), true));

    // Ioctl header: the UID is word 6, independently of the kernel Binder
    // transaction's sender_pid (zero for oneway). Keep the transport TID intact.
    uint32_t ioctlPacket[8] = {1, 0, 48, 0xc0306201, uint32_t(getpid()),
                             uint32_t(getpid()), getuid(), 1};
    data = {ioctlPacket, sizeof(ioctlPacket)};
    assert(translate(sockets[0], &message, sizeof(ioctlPacket), false));
    assert(ioctlPacket[6] == 10007 && ioctlPacket[4] == uint32_t(getpid()));
    ioctlPacket[6] = getuid();
    table.entries[slot].uid = 1000;
    assert(translate(sockets[0], &message, sizeof(ioctlPacket), false));
    assert(ioctlPacket[6] == 1000);
    ioctlPacket[6] = getuid();
    ++table.entries[slot].start; // A stale/reused PID must not inherit privilege.
    assert(translate(sockets[0], &message, sizeof(ioctlPacket), false));
    assert(ioctlPacket[6] == getuid());
    message.msg_flags = MSG_TRUNC;
    assert(!translate(sockets[0], &message, sizeof(ioctlPacket), false));
    message.msg_flags = 0;
    assert(!translate(sockets[0], &message, sizeof(ioctlPacket) - 1, false));
    close(sockets[0]);
    close(sockets[1]);
    puts("Binder identity: PID zero, forged credentials, stale PID and both headers passed");
}
