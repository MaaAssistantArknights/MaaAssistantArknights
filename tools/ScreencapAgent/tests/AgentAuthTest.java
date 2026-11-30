import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.OutputStream;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import javax.crypto.Cipher;
import javax.crypto.Mac;
import javax.crypto.spec.ChaCha20ParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/** 不依赖 Android 运行时的宿主认证、安全记录回归测试及 C++ 测试对端。 */
public final class AgentAuthTest {
    private static final byte[] TOKEN = new byte[32];
    private static final Method CONNECT;
    private static final Method PARSE;
    private static final Method CRYPT;
    private static final Method AUTHENTICATE;
    private static final Constructor<?> CHANNEL;
    private static final Method READ_RECORD;
    private static final Method WRITE_RECORD;
    private static final Method WRITE_PREFIX;
    private static final Field SEND_SEQUENCE;
    private static final Field RECEIVE_SEQUENCE;

    static {
        try {
            Class<?> agent = Class.forName("plus.maa.screencap.Agent");
            CONNECT = agent.getDeclaredMethod("connectAny", List.class, int.class, byte[].class);
            CONNECT.setAccessible(true);
            PARSE = agent.getDeclaredMethod("parseToken", String.class);
            PARSE.setAccessible(true);
            CRYPT = agent.getDeclaredMethod("crypt", byte[].class, byte[].class, long.class);
            CRYPT.setAccessible(true);
            AUTHENTICATE = agent.getDeclaredMethod("authenticateHost", Socket.class, byte[].class);
            AUTHENTICATE.setAccessible(true);
            Class<?> secureChannel = Class.forName("plus.maa.screencap.Agent$SecureChannel");
            CHANNEL = secureChannel.getDeclaredConstructor(byte[][].class);
            CHANNEL.setAccessible(true);
            READ_RECORD = secureChannel.getDeclaredMethod("readRecord", DataInputStream.class, int.class);
            READ_RECORD.setAccessible(true);
            WRITE_RECORD = secureChannel.getDeclaredMethod("writeRecord", OutputStream.class, byte[].class);
            WRITE_RECORD.setAccessible(true);
            WRITE_PREFIX = secureChannel.getDeclaredMethod("writeRecord", OutputStream.class, byte[].class, int.class);
            WRITE_PREFIX.setAccessible(true);
            SEND_SEQUENCE = secureChannel.getDeclaredField("sendSequence");
            SEND_SEQUENCE.setAccessible(true);
            RECEIVE_SEQUENCE = secureChannel.getDeclaredField("receiveSequence");
            RECEIVE_SEQUENCE.setAccessible(true);
            Arrays.fill(TOKEN, 0, 16, (byte) 0x12);
            Arrays.fill(TOKEN, 16, 32, (byte) 0x34);
        } catch (ReflectiveOperationException e) {
            throw new ExceptionInInitializerError(e);
        }
    }

    private static Socket connect(List<String> hosts, int port) throws Exception {
        try {
            Object connection = CONNECT.invoke(null, hosts, port, TOKEN);
            Field socket = connection.getClass().getDeclaredField("socket");
            socket.setAccessible(true);
            return (Socket) socket.get(connection);
        } catch (InvocationTargetException e) {
            throw (Exception) e.getCause();
        }
    }

    private static byte[] proof(byte[] key, String label, byte[] hostNonce, byte[] agentNonce) throws Exception {
        byte[] labelBytes = label.getBytes(StandardCharsets.US_ASCII);
        byte[] data = new byte[labelBytes.length + hostNonce.length + agentNonce.length];
        System.arraycopy(labelBytes, 0, data, 0, labelBytes.length);
        System.arraycopy(hostNonce, 0, data, labelBytes.length, hostNonce.length);
        System.arraycopy(agentNonce, 0, data, labelBytes.length + hostNonce.length, agentNonce.length);
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(new SecretKeySpec(key, "HmacSHA256"));
        return mac.doFinal(data);
    }

    private static void serve(ServerSocket server, boolean valid, int version) throws Exception {
        try (Socket peer = server.accept()) {
            peer.setSoTimeout(4000);
            DataInputStream in = new DataInputStream(peer.getInputStream());
            DataOutputStream out = new DataOutputStream(peer.getOutputStream());
            out.writeInt(0x4D434155);
            out.writeInt(version);
            byte[] hostNonce = new byte[32];
            Arrays.fill(hostNonce, (byte) 0x22);
            if (version == 3) {
                out.write(hostNonce);
            }
            out.flush();
            if (version != 3) {
                // 旧版头部会在 challenge 到达前拒绝。
                try {
                    if (in.read() != -1) {
                        throw new AssertionError("old protocol candidate received data");
                    }
                } catch (java.net.SocketException | java.io.EOFException expected) {
                    // 关闭未读的 socket 可能表现为 EOF 或 RST。
                }
                return;
            }

            byte[] agentNonce = new byte[32];
            byte[] agentProof = new byte[32];
            in.readFully(agentNonce);
            in.readFully(agentProof);
            byte[] expected = proof(Arrays.copyOfRange(TOKEN, 16, 32),
                    "MAA-Screencap-Agent-v3/agent-proof", hostNonce, agentNonce);
            if (!MessageDigest.isEqual(agentProof, expected)) {
                throw new AssertionError("agent challenge proof mismatch");
            }
            byte[] hostProof = proof(Arrays.copyOfRange(TOKEN, 0, 16),
                    "MAA-Screencap-Agent-v3/host-proof", hostNonce, agentNonce);
            if (!valid) {
                hostProof[0] ^= 1;
            }
            out.write(hostProof);
            out.flush();
            if (!valid) {
                // 错误宿主 proof 必须失败，候选不能收到后续的截图或握手数据。
                try {
                    if (in.read() != -1) {
                        throw new AssertionError("unauthenticated host received session data");
                    }
                } catch (java.net.SocketException | java.io.EOFException expectedClose) {
                    // 对端可以直接关闭未完成握手的 socket。
                }
            }
        }
    }

    private static void reject(boolean valid, int version) throws Exception {
        ExecutorService executor = Executors.newSingleThreadExecutor();
        try (ServerSocket server = new ServerSocket(0, 1, InetAddress.getByName("127.0.0.1"))) {
            Future<?> peer = executor.submit(() -> {
                serve(server, valid, version);
                return null;
            });
            try (Socket ignored = connect(List.of("127.0.0.1"), server.getLocalPort())) {
                throw new AssertionError("unauthenticated host was accepted");
            } catch (IOException expected) {
                peer.get(5, TimeUnit.SECONDS);
            }
        } finally {
            executor.shutdownNow();
        }
    }

    private static Object invoke(Method method, Object receiver, Object... args) throws Exception {
        try {
            return method.invoke(receiver, args);
        } catch (InvocationTargetException e) {
            Throwable cause = e.getCause();
            if (cause instanceof Exception) {
                throw (Exception) cause;
            }
            if (cause instanceof Error) {
                throw (Error) cause;
            }
            throw e;
        }
    }

    private static byte[] pattern(int length, int salt) {
        byte[] data = new byte[length];
        for (int i = 0; i < length; i++) {
            data[i] = (byte) (i * 37 + salt);
        }
        return data;
    }

    private static void equal(byte[] expected, byte[] actual, String description) {
        if (!Arrays.equals(expected, actual)) {
            throw new AssertionError(description);
        }
    }

    // 独立 JCE oracle 不调用生产 crypt、recordTag、putInt 或 putLong。
    private static byte[] jceCrypt(byte[] data, byte[] key, long sequence) throws Exception {
        byte[] nonce = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN).putLong(sequence).array();
        Cipher cipher = Cipher.getInstance("ChaCha20");
        cipher.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(key, "ChaCha20"),
                new ChaCha20ParameterSpec(nonce, 0));
        return cipher.doFinal(data);
    }

    private static byte[] jceTag(byte[] key, int direction, long sequence, byte[] ciphertext) throws Exception {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        DataOutputStream data = new DataOutputStream(bytes);
        data.write("record".getBytes(StandardCharsets.US_ASCII));
        data.writeByte(direction);
        data.writeLong(sequence);
        data.writeInt(ciphertext.length);
        data.write(ciphertext);
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(new SecretKeySpec(key, "HmacSHA256"));
        return Arrays.copyOf(mac.doFinal(bytes.toByteArray()), 16);
    }

    private static byte[] jceRecord(byte[] encryptionKey, byte[] authenticationKey,
            int direction, long sequence, byte[] plaintext) throws Exception {
        byte[] ciphertext = jceCrypt(plaintext, encryptionKey, sequence);
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        DataOutputStream data = new DataOutputStream(bytes);
        data.writeInt(ciphertext.length);
        data.write(ciphertext);
        data.write(jceTag(authenticationKey, direction, sequence, ciphertext));
        return bytes.toByteArray();
    }

    private static byte[] jceReadRecord(DataInputStream in, byte[][] keys, long sequence) throws Exception {
        int length = in.readInt();
        if (length < 0 || length > 4096) {
            throw new AssertionError("unexpected production record length");
        }
        byte[] ciphertext = new byte[length];
        byte[] tag = new byte[16];
        in.readFully(ciphertext);
        in.readFully(tag);
        equal(jceTag(keys[3], 1, sequence, ciphertext), tag, "production record tag mismatch");
        return jceCrypt(ciphertext, keys[2], sequence);
    }

    private static Object channel(byte[][] keys, long sequence) throws Exception {
        Object channel = CHANNEL.newInstance((Object) keys);
        SEND_SEQUENCE.setLong(channel, sequence);
        RECEIVE_SEQUENCE.setLong(channel, sequence);
        return channel;
    }

    private static byte[] readRecord(Object channel, byte[] wire, int maxSize) throws Exception {
        DataInputStream in = new DataInputStream(new ByteArrayInputStream(wire));
        byte[] plaintext = (byte[]) invoke(READ_RECORD, channel, in, maxSize);
        if (in.available() != 0) {
            throw new AssertionError("production reader left trailing record bytes");
        }
        return plaintext;
    }

    private static void rejectRecord(Object channel, byte[] wire, int maxSize,
            String expectedMessage, String description) throws Exception {
        long sequence = RECEIVE_SEQUENCE.getLong(channel);
        try {
            readRecord(channel, wire, maxSize);
            throw new AssertionError(description + " was accepted");
        } catch (IOException expected) {
            if (expectedMessage == null ? !(expected instanceof EOFException)
                    : !expectedMessage.equals(expected.getMessage())) {
                throw new AssertionError(description + " failed for the wrong reason", expected);
            }
        }
        if (RECEIVE_SEQUENCE.getLong(channel) != sequence) {
            throw new AssertionError(description + " advanced the receive sequence");
        }
    }

    private static void testCryptInterop() throws Exception {
        byte[] key = pattern(32, 19);
        long[] sequences = {0, 1, 2, 0xffff_ffffL, 0x1_0000_0000L, 0x1_0000_0001L,
            0x0123_4567_89ab_cdefL, Long.MAX_VALUE, Long.MIN_VALUE, -1L};
        int[] lengths = {0, 1, 63, 64, 65, 127, 128, 129, 193, 1025};
        for (long sequence : sequences) {
            for (int length : lengths) {
                byte[] plaintext = pattern(length, 71);
                byte[] expected = jceCrypt(plaintext, key, sequence);
                byte[] actual = plaintext.clone();
                invoke(CRYPT, null, actual, key, sequence);
                equal(expected, actual, "ChaCha20 JCE encryption mismatch at sequence "
                        + Long.toUnsignedString(sequence) + ", length " + length);
                equal(plaintext, jceCrypt(actual, key, sequence), "JCE could not decrypt production ciphertext");
                invoke(CRYPT, null, expected, key, sequence);
                equal(plaintext, expected, "production could not decrypt JCE ciphertext");
            }
        }
    }

    private static void testRecords() throws Exception {
        byte[][] keys = {pattern(32, 11), pattern(32, 43), pattern(32, 79), pattern(32, 113)};
        int[] lengths = {0, 1, 8, 63, 64, 65, 127, 128, 129, 1025};
        for (long first : new long[] {0, 0xffff_fffeL, 0x1_0000_0001L, Long.MAX_VALUE}) {
            Object channel = channel(keys, first);
            for (int i = 0; i < lengths.length; i++) {
                long sequence = first + i;
                byte[] plaintext = pattern(lengths[i], 17 + i);
                equal(plaintext, readRecord(channel, jceRecord(keys[0], keys[1], 0, sequence, plaintext),
                        plaintext.length), "production could not read JCE host record");
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                byte[] source = plaintext.clone();
                if ((i & 1) == 0) {
                    invoke(WRITE_RECORD, channel, out, source);
                } else {
                    source = Arrays.copyOf(plaintext, plaintext.length + 7);
                    Arrays.fill(source, plaintext.length, source.length, (byte) 0x5a);
                    invoke(WRITE_PREFIX, channel, out, source, plaintext.length);
                    for (int j = plaintext.length; j < source.length; j++) {
                        if (source[j] != (byte) 0x5a) {
                            throw new AssertionError("production writer changed bytes beyond its prefix");
                        }
                    }
                }
                equal(plaintext, Arrays.copyOf(source, plaintext.length), "production writer changed its input");
                equal(jceRecord(keys[2], keys[3], 1, sequence, plaintext), out.toByteArray(),
                        "production wire direction/sequence/length/ciphertext/tag mismatch");
                equal(plaintext, jceReadRecord(new DataInputStream(new ByteArrayInputStream(out.toByteArray())),
                        keys, sequence), "JCE could not read production agent record");
                if (SEND_SEQUENCE.getLong(channel) != sequence + 1
                        || RECEIVE_SEQUENCE.getLong(channel) != sequence + 1) {
                    throw new AssertionError("production record sequence did not advance exactly once");
                }
            }
        }

        byte[] plaintext = pattern(8, 67);
        byte[] valid = jceRecord(keys[0], keys[1], 0, 0, plaintext);
        Object channel = channel(keys, 0);
        String badTag = "secure record authentication failed";
        String badSize = "invalid secure record size";
        rejectRecord(channel, jceRecord(keys[0], keys[1], 1, 0, plaintext), 8, badTag, "wrong direction");
        rejectRecord(channel, jceRecord(keys[2], keys[3], 1, 0, plaintext), 8, badTag, "reflected agent record");
        rejectRecord(channel, jceRecord(keys[0], keys[1], 0, 1, plaintext), 8, badTag, "future sequence");
        rejectRecord(channel, jceRecord(keys[0], keys[1], 0, 0x1_0000_0000L, plaintext),
                8, badTag, "changed high sequence bits");
        for (int offset : new int[] {4, 11, 12, valid.length - 1}) {
            byte[] corrupt = valid.clone();
            corrupt[offset] ^= 1;
            rejectRecord(channel, corrupt, 8, badTag, "tampered payload/tag at " + offset);
        }
        for (int length : new int[] {-1, 9, Integer.MAX_VALUE}) {
            rejectRecord(channel, ByteBuffer.allocate(4).putInt(length).array(), 8, badSize, "invalid length");
        }
        for (int length : new int[] {7, 9}) {
            byte[] resized = ByteBuffer.allocate(4 + length + 16).putInt(length)
                    .put(Arrays.copyOfRange(valid, 4, 4 + length))
                    .put(Arrays.copyOfRange(valid, valid.length - 16, valid.length)).array();
            rejectRecord(channel, resized, 9, badTag, "tampered record length");
        }
        for (int length : new int[] {0, 3, 4, 11, 12, valid.length - 1}) {
            rejectRecord(channel, Arrays.copyOf(valid, length), 8, null, "truncated record");
        }
        equal(plaintext, readRecord(channel, valid, 8), "valid record rejected after invalid records");
        rejectRecord(channel, valid, 8, badTag, "replayed record");
        equal(plaintext, readRecord(channel, jceRecord(keys[0], keys[1], 0, 1, plaintext), 8),
                "replay rejection desynchronized the next record");
        Object high = channel(keys, 0x1_0000_0000L);
        rejectRecord(high, valid, 8, badTag, "low sequence replay into high sequence");
    }

    private static void testChallengeReplay() throws Exception {
        ExecutorService executor = Executors.newSingleThreadExecutor();
        try (ServerSocket server = new ServerSocket(0, 2, InetAddress.getByName("127.0.0.1"))) {
            server.setSoTimeout(4000);
            Future<?> host = executor.submit(() -> {
                byte[] hostNonce = pattern(32, 31);
                byte[] previousNonce = null;
                byte[] previousProof = null;
                for (int attempt = 0; attempt < 2; attempt++) {
                    try (Socket peer = server.accept()) {
                        peer.setSoTimeout(4000);
                        DataInputStream in = new DataInputStream(peer.getInputStream());
                        DataOutputStream out = new DataOutputStream(peer.getOutputStream());
                        out.writeInt(0x4D434155);
                        out.writeInt(3);
                        out.write(hostNonce);
                        out.flush();
                        byte[] agentNonce = new byte[32];
                        byte[] agentProof = new byte[32];
                        in.readFully(agentNonce);
                        in.readFully(agentProof);
                        equal(proof(Arrays.copyOfRange(TOKEN, 16, 32),
                                "MAA-Screencap-Agent-v3/agent-proof", hostNonce, agentNonce),
                                agentProof, "replay test agent proof mismatch");
                        if (attempt == 0) {
                            previousNonce = agentNonce;
                            previousProof = proof(Arrays.copyOfRange(TOKEN, 0, 16),
                                    "MAA-Screencap-Agent-v3/host-proof", hostNonce, agentNonce);
                        } else if (Arrays.equals(previousNonce, agentNonce)) {
                            throw new AssertionError("agent nonce was reused across handshakes");
                        }
                        out.write(previousProof);
                        out.flush();
                        if (attempt == 1) {
                            try {
                                if (in.read() != -1) {
                                    throw new AssertionError("replayed host proof received session data");
                                }
                            } catch (SocketException expected) {
                                // 拒绝旧 proof 后关闭连接也可以表现为 RST。
                            }
                        }
                    }
                }
                return null;
            });
            try (Socket accepted = connect(List.of("127.0.0.1"), server.getLocalPort())) {
                if (!accepted.isConnected()) {
                    throw new AssertionError("initial replay-test handshake failed");
                }
            }
            try (Socket ignored = connect(List.of("127.0.0.1"), server.getLocalPort())) {
                throw new AssertionError("old host proof was accepted for a fresh agent nonce");
            } catch (IOException expected) {
                if (expected.getCause() == null
                        || !"host challenge authentication failed".equals(expected.getCause().getMessage())) {
                    throw new AssertionError("challenge replay failed for the wrong reason", expected);
                }
            }
            host.get(5, TimeUnit.SECONDS);
        } finally {
            executor.shutdownNow();
        }
    }

    private static byte[] frame() throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        DataOutputStream out = new DataOutputStream(bytes);
        for (int value : new int[] {0x4D434652, 2, 1, 2, 1, 1, 16, 1, 6, 0, 0, 0}) {
            out.writeInt(value);
        }
        for (int i = 0; i < 6; i++) {
            out.writeByte(0x12);
        }
        return bytes.toByteArray();
    }

    /** 仅连接 C++ 测试监听端口；使用生产认证与记录层，不启动 Android 代理。 */
    private static void runPeer(int port, byte[] token) throws Exception {
        try (Socket socket = new Socket()) {
            socket.connect(new InetSocketAddress("127.0.0.1", port), 4000);
            socket.setTcpNoDelay(true);
            socket.setSoTimeout(4000);
            Object channel = invoke(AUTHENTICATE, null, socket, token);
            socket.setSoTimeout(0);
            DataInputStream in = new DataInputStream(socket.getInputStream());
            DataOutputStream out = new DataOutputStream(socket.getOutputStream());
            out.writeInt(0x4D434150);
            out.writeInt(3);
            out.writeInt(32);
            out.writeInt(0);
            out.flush();
            byte[] response = frame();
            try {
                while (true) {
                    byte[] request = (byte[]) invoke(READ_RECORD, channel, in, 8);
                    if (request.length != 8 || request[0] != 1) {
                        throw new IOException("invalid capture request");
                    }
                    invoke(WRITE_RECORD, channel, out, response);
                }
            } catch (EOFException | SocketException expected) {
                // 宿主正常关闭或重置连接；不打印凭据或启动其他代理进程。
            }
        }
    }

    private static void testPeer(boolean reset) throws Exception {
        ExecutorService executor = Executors.newSingleThreadExecutor();
        try (ServerSocket server = new ServerSocket(0, 1, InetAddress.getByName("127.0.0.1"))) {
            server.setSoTimeout(4000);
            Future<?> agent = executor.submit(() -> {
                runPeer(server.getLocalPort(), TOKEN);
                return null;
            });
            try (Socket peer = server.accept()) {
                peer.setSoTimeout(4000);
                DataInputStream in = new DataInputStream(peer.getInputStream());
                DataOutputStream out = new DataOutputStream(peer.getOutputStream());
                byte[] hostNonce = pattern(32, 53);
                out.writeInt(0x4D434155);
                out.writeInt(3);
                out.write(hostNonce);
                out.flush();
                byte[] agentNonce = new byte[32];
                byte[] agentProof = new byte[32];
                in.readFully(agentNonce);
                in.readFully(agentProof);
                equal(proof(Arrays.copyOfRange(TOKEN, 16, 32), "MAA-Screencap-Agent-v3/agent-proof",
                        hostNonce, agentNonce), agentProof, "peer agent proof mismatch");
                out.write(proof(Arrays.copyOfRange(TOKEN, 0, 16), "MAA-Screencap-Agent-v3/host-proof",
                        hostNonce, agentNonce));
                out.flush();
                for (int expected : new int[] {0x4D434150, 3, 32, 0}) {
                    if (in.readInt() != expected) {
                        throw new AssertionError("peer plaintext hello mismatch");
                    }
                }
                String prefix = "MAA-Screencap-Agent-v3/";
                byte[][] keys = {proof(TOKEN, prefix + "host-encryption", hostNonce, agentNonce),
                    proof(TOKEN, prefix + "host-authentication", hostNonce, agentNonce),
                    proof(TOKEN, prefix + "agent-encryption", hostNonce, agentNonce),
                    proof(TOKEN, prefix + "agent-authentication", hostNonce, agentNonce)};
                for (int sequence = 0; sequence < 3; sequence++) {
                    byte[] request = {1, (byte) sequence, 0, 1, 0, 0, 0, 0};
                    out.write(jceRecord(keys[0], keys[1], 0, sequence, request));
                    out.flush();
                    equal(frame(), jceReadRecord(in, keys, sequence), "peer frame mismatch");
                }
                if (reset) {
                    peer.setSoLinger(true, 0);
                } else {
                    peer.shutdownOutput();
                    if (in.read() != -1) {
                        throw new AssertionError("peer sent data after EOF");
                    }
                }
            }
            agent.get(5, TimeUnit.SECONDS);
        } finally {
            executor.shutdownNow();
        }
    }

    public static void main(String[] args) throws Exception {
        if (args.length != 0) {
            if (args.length != 3 || !"--peer".equals(args[0])) {
                throw new IllegalArgumentException("usage: AgentAuthTest [--peer <port> <hex token>]");
            }
            runPeer(Integer.parseInt(args[1]), (byte[]) invoke(PARSE, null, args[2]));
            return;
        }
        testCryptInterop();
        testRecords();
        testChallengeReplay();
        testPeer(false);
        testPeer(true);
        byte[] chachaKey = new byte[32];
        byte[] keystream = new byte[16];
        CRYPT.invoke(null, keystream, chachaKey, 0L);
        byte[] expectedKeystream = {
            0x76, (byte) 0xb8, (byte) 0xe0, (byte) 0xad, (byte) 0xa0, (byte) 0xf1, 0x3d, (byte) 0x90,
            0x40, 0x5d, 0x6a, (byte) 0xe5, 0x53, (byte) 0x86, (byte) 0xbd, 0x28,
        };
        if (!Arrays.equals(keystream, expectedKeystream)) {
            throw new AssertionError("ChaCha20 test vector mismatch");
        }
        if (!Arrays.equals(TOKEN, (byte[]) PARSE.invoke(null, "12".repeat(16) + "34".repeat(16)))) {
            throw new AssertionError("token decoding failed");
        }
        for (String invalid : List.of("1234", "zz".repeat(32))) {
            try {
                PARSE.invoke(null, invalid);
                throw new AssertionError("invalid token accepted");
            } catch (InvocationTargetException expected) {
                if (!(expected.getCause() instanceof IllegalArgumentException)) {
                    throw expected;
                }
            }
        }
        reject(false, 3);
        reject(true, 2);

        ExecutorService executor = Executors.newFixedThreadPool(2);
        try (ServerSocket server = new ServerSocket(0, 2, InetAddress.getByName("127.0.0.1"))) {
            Future<?> rejected = executor.submit(() -> {
                serve(server, false, 3);
                return null;
            });
            Future<?> accepted = executor.submit(() -> {
                // 同一监听端口模拟两个候选，不要求系统额外配置 loopback 别名。
                Thread.sleep(150);
                serve(server, true, 3);
                return null;
            });
            try (Socket selected = connect(List.of("127.0.0.1", "127.0.0.1"), server.getLocalPort())) {
                if (!selected.isConnected()) {
                    throw new AssertionError("authenticated host was not selected");
                }
            }
            rejected.get(5, TimeUnit.SECONDS);
            accepted.get(5, TimeUnit.SECONDS);
        } finally {
            executor.shutdownNow();
        }
        System.out.println("PASS: JCE ChaCha20/record interop, direction/sequence/length/payload/tag/replay rejection, "
                + "fresh-nonce challenge replay rejection, peer frames and EOF/RST, token parsing, "
                + "bad proof, old protocol, authenticated candidate selection");
    }
}
