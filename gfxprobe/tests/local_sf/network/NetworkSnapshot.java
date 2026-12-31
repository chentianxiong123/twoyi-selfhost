// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.network;

import android.net.*;
import android.os.SystemClock;
import java.io.*;
import java.net.InetAddress;
import java.nio.file.*;
import java.util.ArrayList;

/** Versioned host-default state without vendor Parcel classes or invented network IDs. */
public final class NetworkSnapshot {
    private static final int MAGIC = 0x41434e31;
    public final long serial, timestamp;
    public final Network network;
    public final NetworkCapabilities caps;
    public final LinkProperties links;
    public final boolean blocked;

    private NetworkSnapshot(long serial, long timestamp, Network network,
            NetworkCapabilities caps, LinkProperties links, boolean blocked) {
        this.serial = serial; this.timestamp = timestamp; this.network = network;
        this.caps = caps; this.links = links; this.blocked = blocked;
    }

    public static NetworkSnapshot capture(long serial, Network n, NetworkCapabilities c,
            LinkProperties lp, boolean blocked) {
        return new NetworkSnapshot(serial, SystemClock.elapsedRealtime(),
                c == null || lp == null ? null : n, c, lp, blocked);
    }

    public void write(Path path) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (DataOutputStream out = new DataOutputStream(bytes)) {
            out.writeInt(MAGIC); out.writeLong(serial); out.writeLong(timestamp);
            out.writeLong(network == null ? 0 : network.getNetworkHandle());
            if (network != null) {
                long capabilities = 0;
                for (int i = 0; i <= 35; i++) if (caps.hasCapability(i)) capabilities |= 1L << i;
                int transports = 0;
                for (int i = 0; i <= 8; i++) if (caps.hasTransport(i)) transports |= 1 << i;
                out.writeLong(capabilities); out.writeInt(transports); out.writeBoolean(blocked);
                out.writeInt(caps.getLinkDownstreamBandwidthKbps());
                out.writeInt(caps.getLinkUpstreamBandwidthKbps());
                out.writeUTF(links.getInterfaceName() == null ? "" : links.getInterfaceName());
                out.writeInt(links.getMtu());
                out.writeInt(links.getLinkAddresses().size());
                for (LinkAddress address : links.getLinkAddresses()) {
                    byte[] raw = address.getAddress().getAddress();
                    out.writeInt(raw.length); out.write(raw); out.writeInt(address.getPrefixLength());
                }
                out.writeInt(links.getDnsServers().size());
                for (InetAddress address : links.getDnsServers()) {
                    byte[] raw = address.getAddress(); out.writeInt(raw.length); out.write(raw);
                }
                out.writeInt(links.getRoutes().size());
                for (RouteInfo route : links.getRoutes()) {
                    byte[] destination = route.getDestination().getAddress().getAddress();
                    out.writeInt(destination.length); out.write(destination);
                    out.writeInt(route.getDestination().getPrefixLength());
                    byte[] gateway = route.getGateway().getAddress();
                    out.writeInt(gateway.length); out.write(gateway); out.writeInt(route.getType());
                }
                ProxyInfo proxy = links.getHttpProxy();
                out.writeBoolean(proxy != null);
                if (proxy != null) {
                    out.writeUTF(proxy.getPacFileUrl().toString());
                    out.writeUTF(proxy.getHost() == null ? "" : proxy.getHost());
                    out.writeInt(proxy.getPort()); out.writeInt(proxy.getExclusionList().length);
                    for (String excluded : proxy.getExclusionList()) out.writeUTF(excluded);
                }
            }
        }
        Path temporary = path.resolveSibling("host-network.new");
        Files.write(temporary, bytes.toByteArray());
        Files.move(temporary, path, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
    }

    private static int count(DataInputStream in, int max) throws IOException {
        int n = in.readInt();
        if (n < 0 || n > max) throw new IOException("Network snapshot count");
        return n;
    }

    private static InetAddress address(DataInputStream in) throws IOException {
        int size = in.readInt();
        if (size != 4 && size != 16) throw new IOException("Network address size");
        byte[] raw = new byte[size]; in.readFully(raw); return InetAddress.getByAddress(raw);
    }

    // These mutators/constructors are public platform APIs but hidden from the
    // app SDK. Only the guest system_server calls the reader, never the host app.
    public static NetworkCapabilities emptyCapabilities() throws ReflectiveOperationException {
        NetworkCapabilities caps = new NetworkCapabilities();
        NetworkCapabilities.class.getMethod("clearAll").invoke(caps);
        return caps;
    }

    public static NetworkSnapshot read(Path path) throws IOException {
        byte[] bytes;
        try (InputStream stream = Files.newInputStream(path)) {
            byte[] buffer = new byte[16385]; int size = 0, n;
            while (size < buffer.length && (n = stream.read(buffer, size, buffer.length - size)) > 0) size += n;
            if (size > 16384) throw new IOException("Network snapshot size");
            bytes = java.util.Arrays.copyOf(buffer, size);
        }
        try (DataInputStream in = new DataInputStream(new ByteArrayInputStream(bytes))) {
            if (bytes.length > 16384 || in.readInt() != MAGIC) throw new IOException("Network snapshot version");
            long serial = in.readLong(), timestamp = in.readLong(), handle = in.readLong();
            long age = SystemClock.elapsedRealtime() - timestamp;
            if (age < 0 || age > 6500) throw new IOException("Stale network snapshot");
            Network n = null; NetworkCapabilities caps = null; LinkProperties lp = null; boolean blocked = true;
            if (handle != 0) {
                n = Network.fromNetworkHandle(handle);
                long capabilities = in.readLong(); int transports = in.readInt(); blocked = in.readBoolean();
                if ((capabilities >>> 36) != 0 || (transports >>> 9) != 0)
                    throw new IOException("Network capabilities range");
                caps = emptyCapabilities();
                var addCapability = NetworkCapabilities.class.getMethod("addCapability", int.class);
                var addTransport = NetworkCapabilities.class.getMethod("addTransportType", int.class);
                for (int i = 0; i <= 35; i++) if ((capabilities & (1L << i)) != 0) addCapability.invoke(caps, i);
                for (int i = 0; i <= 8; i++) if ((transports & (1 << i)) != 0) addTransport.invoke(caps, i);
                NetworkCapabilities.class.getMethod("setLinkDownstreamBandwidthKbps", int.class)
                        .invoke(caps, count(in, Integer.MAX_VALUE));
                NetworkCapabilities.class.getMethod("setLinkUpstreamBandwidthKbps", int.class)
                        .invoke(caps, count(in, Integer.MAX_VALUE));
                lp = new LinkProperties(); String iface = in.readUTF();
                if (iface.length() > 64) throw new IOException("Network interface length");
                lp.setInterfaceName(iface.isEmpty() ? null : iface); lp.setMtu(count(in, 65535));
                int size = count(in, 32); ArrayList<LinkAddress> addresses = new ArrayList<>();
                for (int i = 0; i < size; i++) addresses.add(LinkAddress.class
                        .getConstructor(InetAddress.class, int.class).newInstance(address(in), in.readInt()));
                lp.setLinkAddresses(addresses);
                size = count(in, 32); ArrayList<InetAddress> dns = new ArrayList<>();
                for (int i = 0; i < size; i++) dns.add(address(in));
                lp.setDnsServers(dns);
                size = count(in, 64);
                for (int i = 0; i < size; i++) {
                    IpPrefix destination = new IpPrefix(address(in), in.readInt());
                    InetAddress gateway = address(in); int type = in.readInt();
                    try {
                        lp.addRoute(RouteInfo.class.getConstructor(IpPrefix.class, InetAddress.class,
                                String.class, int.class).newInstance(destination, gateway, lp.getInterfaceName(), type));
                    } catch (ReflectiveOperationException e) { throw new IOException("Network route ABI", e); }
                }
                if (in.readBoolean()) {
                    String pac = in.readUTF(), host = in.readUTF(); int port = in.readInt();
                    size = count(in, 128); ArrayList<String> exclusions = new ArrayList<>();
                    for (int i = 0; i < size; i++) exclusions.add(in.readUTF());
                    lp.setHttpProxy(pac.isEmpty() ? ProxyInfo.buildDirectProxy(host, port, exclusions) :
                            ProxyInfo.buildPacProxy(android.net.Uri.parse(pac), port));
                }
            }
            if (in.available() != 0) throw new IOException("Trailing network snapshot bytes");
            return new NetworkSnapshot(serial, timestamp, n, caps, lp, blocked);
        } catch (IllegalArgumentException | ReflectiveOperationException e) {
            throw new IOException("Invalid network snapshot", e);
        }
    }
}
