# Standalone Unix request/reply prototype

This host-side prototype tests a versioned registry plus cross-process request,
reply, and disconnect path over one AF_UNIX SOCK_SEQPACKET connection per peer.
It is not Android Binder and does not implement Binder objects, callbacks,
oneway transactions, FD/PTR/FDA translation, death notifications, or Android
libbinder's device/ioctl/mmap interface. Do not call this Binder-compatible.

Build and run the two-process smoke test:

    make clean check

The test starts brokerd, starts a service process that registers agent.echo,
then starts an independent client that looks it up and makes a transaction.
The broker obtains peer PID/UID with SO_PEERCRED for logging. The local socket
has mode 0600; this is only a same-user prototype, not an authorization model.

The protocol is deliberately project-owned. Its only value here is to prove
the request/reply orchestration shape independent of Twoyi-private libraries.
It is not the internal transport selected for Android Binder. The next Binder
implementation must retain the guest-visible Android UAPI and be validated by
standard Android consumers before it can support a modern Android guest.
