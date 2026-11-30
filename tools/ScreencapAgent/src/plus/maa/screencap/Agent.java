package plus.maa.screencap;

import android.graphics.Bitmap;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.hardware.HardwareBuffer;
import android.media.Image;
import android.os.Build;
import android.os.IBinder;

import java.io.BufferedReader;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.EOFException;
import java.io.FileReader;
import java.io.IOException;
import java.io.OutputStream;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.IntBuffer;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import javax.crypto.Mac;
import javax.crypto.spec.SecretKeySpec;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashSet;
import java.util.List;

/**
 * MAA 截图代理：常驻于设备内，按需截取一帧已缩小的画面，只回传与上一帧不同的区块。
 *
 * <p>启动方式（由 MaaCore 通过 adb 推送并拉起，不需要安装）：
 * <pre>CLASSPATH=/data/local/tmp/xxx app_process /data/local/tmp plus.maa.screencap.Agent HOST PORT TOKEN</pre>
 * 进程主动连接 HOST:PORT，之后请求与应答都走这一条 TCP 连接；连接断开或长时间无请求时自行退出。
 * HOST 只是首选地址：宿主是从设备的邻居表里猜出来的，未必正确，所以邻居表里的其余地址也会同时尝试，
 * 先完成双向认证的连接生效。TOKEN 是经 ADB 传入的 64 位十六进制字符串，前后各 128 bit 分别认证宿主与代理；
 * 随机挑战防止凭据重放，成功握手后所有请求与帧数据均使用派生会话密钥加密并认证。
 *
 * <p>协议版本 3（整数均为大端）：
 * <ul>
 *   <li>宿主认证（宿主 → 代理）：magic "MCAU"、版本、32 字节随机挑战；代理返回随机挑战和 HMAC proof，宿主验证后返回自己的 HMAC proof。</li>
 *   <li>握手（代理 → 宿主）：magic "MCAP"、版本、SDK 版本、状态；状态非 0 时后跟长度 + UTF-8 错误信息，随后代理退出。</li>
 *   <li>成功握手后，TCP 上的每条记录均为明文长度、大端密文和 16 字节 HMAC 标签；方向密钥、序号和会话随机数共同防止伪造与重放。</li>
 *   <li>加密请求明文（8 字节）：op(1)、flags(1)、短边目标像素数(2)、保留(4)。加密应答明文为 12 个 int 的帧头 + 负载；错误为 magic "MCER" + 长度 + UTF-8 错误信息。</li>
 * </ul>
 * 负载为 BGR888：关键帧是整幅画面；增量帧先是区块位图（行优先，每字节低位在前），再依次是各脏区块的像素。
 */
public final class Agent {
    private static final int MAGIC_AUTH = 0x4D434155; // "MCAU"
    private static final int MAGIC_HELLO = 0x4D434150; // "MCAP"
    private static final int MAGIC_FRAME = 0x4D434652; // "MCFR"
    private static final int MAGIC_ERROR = 0x4D434552; // "MCER"
    private static final int PROTOCOL_VERSION = 3;
    private static final int AUTH_TOKEN_SIZE = 16;
    private static final int NONCE_SIZE = 32;
    private static final int RECORD_TAG_SIZE = 16;

    private static final int OP_CAPTURE = 1;
    private static final int REQ_FLAG_KEYFRAME = 1; // 要求回传整幅画面
    private static final int REQ_FLAG_CHECKSUM = 2; // 要求附带整幅画面的校验值，供宿主核对增量还原结果

    private static final int FRAME_FLAG_KEYFRAME = 1;
    private static final int FRAME_FLAG_CHECKSUM = 2;

    private static final int HEADER_INTS = 12;
    private static final int HEADER_SIZE = HEADER_INTS * 4;
    private static final int TILE = 16;

    private static final int CONNECT_TIMEOUT_MS = 2000;
    // 宿主长时间不截图时退出以释放设备内存，宿主下次截图发现连接已断会重新拉起
    private static final int IDLE_TIMEOUT_MS = 5 * 60 * 1000;

    private Agent() {}

    public static void main(String[] args) {
        int code = 0;
        try {
            run(args);
        } catch (Throwable t) {
            t.printStackTrace();
            code = 1;
        }
        // 截图读回会拉起渲染线程，必须显式退出
        System.exit(code);
    }

    private static void run(String[] args) throws Exception {
        if (args.length < 3) {
            System.err.println("usage: Agent HOST PORT TOKEN");
            throw new IllegalArgumentException("missing arguments");
        }
        final String host = args[0];
        final int port = Integer.parseInt(args[1]);
        final byte[] token = parseToken(args[2]);

        Connection connection = connectAny(candidateHosts(host), port, token);
        Socket socket = connection.socket;
        socket.setTcpNoDelay(true);
        socket.setSoTimeout(IDLE_TIMEOUT_MS);
        OutputStream out = socket.getOutputStream();
        DataInputStream in = new DataInputStream(socket.getInputStream());

        Capturer capturer = null;
        String failure = null;
        try {
            capturer = new Capturer();
        } catch (Throwable t) {
            failure = "sdk " + Build.VERSION.SDK_INT + " is not supported: " + t;
        }

        byte[] hello = new byte[16];
        putInt(hello, 0, MAGIC_HELLO);
        putInt(hello, 4, PROTOCOL_VERSION);
        putInt(hello, 8, Build.VERSION.SDK_INT);
        putInt(hello, 12, failure == null ? 0 : 1);
        out.write(hello);
        if (failure != null) {
            writeMessage(out, -1, failure);
            throw new IllegalStateException(failure);
        }

        final Encoder encoder = new Encoder();
        while (true) {
            final byte[] request;
            try {
                request = connection.channel.readRecord(in, 8);
            } catch (EOFException | SocketTimeoutException e) {
                return;
            }
            if (request.length != 8) {
                throw new IOException("invalid capture request size");
            }
            if (request[0] != OP_CAPTURE) {
                connection.channel.writeRecord(out, messageBytes(MAGIC_ERROR, "unknown op " + request[0]));
                continue;
            }
            final int flags = request[1] & 0xff;
            final int targetShortSide = ((request[2] & 0xff) << 8) | (request[3] & 0xff);

            final long t0 = System.nanoTime();
            try {
                capturer.capture(targetShortSide, encoder);
            } catch (Throwable t) {
                Throwable cause = t.getCause() != null ? t.getCause() : t;
                connection.channel.writeRecord(out, messageBytes(MAGIC_ERROR, "capture failed: " + cause));
                continue;
            }
            final long t1 = System.nanoTime();
            final int length = encoder.encodePixels(capturer.sourceWidth, capturer.sourceHeight, flags);
            final byte[] buffer = encoder.buffer;
            putInt(buffer, 36, (int) ((t1 - t0) / 1000));
            putInt(buffer, 40, (int) ((System.nanoTime() - t1) / 1000));
            connection.channel.writeRecord(out, buffer, length);
        }
    }

    /** 首选地址在前，其后是邻居表（/proc/net/arp）里的其余 IPv4 地址。 */
    private static List<String> candidateHosts(String preferred) {
        LinkedHashSet<String> hosts = new LinkedHashSet<>();
        hosts.add(preferred);
        try (BufferedReader reader = new BufferedReader(new FileReader("/proc/net/arp"))) {
            String line;
            while ((line = reader.readLine()) != null) {
                String first = line.trim().split("\\s+")[0];
                if (first.matches("\\d{1,3}(\\.\\d{1,3}){3}")) {
                    hosts.add(first);
                }
            }
        } catch (IOException e) {
            // 读不到就只用首选地址
        }
        return new ArrayList<>(hosts);
    }

    private static byte[] parseToken(String hex) {
        if (hex.length() != AUTH_TOKEN_SIZE * 4) {
            throw new IllegalArgumentException("invalid authentication token length");
        }
        byte[] token = new byte[AUTH_TOKEN_SIZE * 2];
        for (int i = 0; i < token.length; i++) {
            int high = Character.digit(hex.charAt(i * 2), 16);
            int low = Character.digit(hex.charAt(i * 2 + 1), 16);
            if (high < 0 || low < 0) {
                throw new IllegalArgumentException("invalid authentication token");
            }
            token[i] = (byte) ((high << 4) | low);
        }
        return token;
    }

    /** 同时连接候选地址；仅完成双向认证的通道可以获胜。 */
    private static Connection connectAny(List<String> hosts, final int port, byte[] token) throws Exception {
        final Object lock = new Object();
        final Connection[] winner = new Connection[1];
        final IOException[] failure = new IOException[1];
        final int[] pending = {hosts.size()};
        for (final String host : hosts) {
            Thread thread = new Thread(() -> {
                Socket socket = new Socket();
                Connection authenticated = null;
                IOException error = null;
                try {
                    socket.connect(new InetSocketAddress(host, port), CONNECT_TIMEOUT_MS);
                    socket.setSoTimeout(CONNECT_TIMEOUT_MS);
                    authenticated = new Connection(socket, authenticateHost(socket, token));
                } catch (IOException e) {
                    error = e;
                }
                boolean won = false;
                synchronized (lock) {
                    if (authenticated != null && winner[0] == null) {
                        winner[0] = authenticated;
                        won = true;
                    } else if (error != null) {
                        failure[0] = error;
                    }
                    pending[0]--;
                    lock.notifyAll();
                }
                if (!won) {
                    try {
                        socket.close();
                    } catch (IOException ignored) {
                        // 没用上的连接，关不掉也无妨
                    }
                }
            });
            thread.setDaemon(true);
            thread.start();
        }
        synchronized (lock) {
            while (winner[0] == null && pending[0] > 0) {
                lock.wait();
            }
            if (winner[0] != null) {
                return winner[0];
            }
        }
        throw new IOException("cannot reach the host via " + hosts + " port " + port, failure[0]);
    }

    private static SecureChannel authenticateHost(Socket socket, byte[] token) throws IOException {
        try {
            DataInputStream in = new DataInputStream(socket.getInputStream());
            OutputStream out = socket.getOutputStream();
            if (in.readInt() != MAGIC_AUTH || in.readInt() != PROTOCOL_VERSION) {
                throw new IOException("unexpected host authentication header");
            }
            byte[] hostNonce = new byte[NONCE_SIZE];
            in.readFully(hostNonce);
            byte[] agentNonce = new byte[NONCE_SIZE];
            new SecureRandom().nextBytes(agentNonce);
            byte[] agentProof = hmac(Arrays.copyOfRange(token, AUTH_TOKEN_SIZE, token.length),
                    labeledData("MAA-Screencap-Agent-v3/agent-proof", hostNonce, agentNonce));
            out.write(agentNonce);
            out.write(agentProof);
            out.flush();

            byte[] hostProof = new byte[32];
            in.readFully(hostProof);
            byte[] expectedHostProof = hmac(Arrays.copyOfRange(token, 0, AUTH_TOKEN_SIZE),
                    labeledData("MAA-Screencap-Agent-v3/host-proof", hostNonce, agentNonce));
            if (!MessageDigest.isEqual(hostProof, expectedHostProof)) {
                throw new IOException("host challenge authentication failed");
            }
            byte[][] keys = new byte[][] {
                derive(token, "MAA-Screencap-Agent-v3/host-encryption", hostNonce, agentNonce),
                derive(token, "MAA-Screencap-Agent-v3/host-authentication", hostNonce, agentNonce),
                derive(token, "MAA-Screencap-Agent-v3/agent-encryption", hostNonce, agentNonce),
                derive(token, "MAA-Screencap-Agent-v3/agent-authentication", hostNonce, agentNonce),
            };
            return new SecureChannel(keys);
        } catch (IOException e) {
            throw e;
        } catch (Exception e) {
            throw new IOException("secure channel setup failed", e);
        }
    }

    private static final class Connection {
        final Socket socket;
        final SecureChannel channel;

        Connection(Socket socket, SecureChannel channel) {
            this.socket = socket;
            this.channel = channel;
        }
    }

    private static final class SecureChannel {
        private final byte[][] keys;
        private long sendSequence;
        private long receiveSequence;

        SecureChannel(byte[][] keys) {
            this.keys = keys;
        }

        byte[] readRecord(DataInputStream in, int maxSize) throws IOException {
            int length = in.readInt();
            if (length < 0 || length > maxSize) {
                throw new IOException("invalid secure record size");
            }
            byte[] ciphertext = new byte[length];
            byte[] tag = new byte[RECORD_TAG_SIZE];
            in.readFully(ciphertext);
            in.readFully(tag);
            byte[] expected = recordTag(keys[1], 0, receiveSequence, ciphertext);
            if (!MessageDigest.isEqual(tag, Arrays.copyOf(expected, RECORD_TAG_SIZE))) {
                throw new IOException("secure record authentication failed");
            }
            crypt(ciphertext, keys[0], receiveSequence);
            receiveSequence++;
            return ciphertext;
        }

        void writeRecord(OutputStream out, byte[] plaintext) throws IOException {
            writeRecord(out, plaintext, plaintext.length);
        }

        void writeRecord(OutputStream out, byte[] plaintext, int length) throws IOException {
            byte[] ciphertext = Arrays.copyOf(plaintext, length);
            crypt(ciphertext, keys[2], sendSequence);
            byte[] tag = recordTag(keys[3], 1, sendSequence, ciphertext);
            DataOutputStream data = new DataOutputStream(out);
            data.writeInt(length);
            data.write(ciphertext);
            data.write(tag, 0, RECORD_TAG_SIZE);
            data.flush();
            sendSequence++;
        }
    }

    private static byte[] derive(byte[] key, String label, byte[] hostNonce, byte[] agentNonce) throws Exception {
        return hmac(key, labeledData(label, hostNonce, agentNonce));
    }

    private static byte[] hmac(byte[] key, byte[] message) throws Exception {
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(new SecretKeySpec(key, "HmacSHA256"));
        return mac.doFinal(message);
    }

    private static byte[] labeledData(String label, byte[] hostNonce, byte[] agentNonce) {
        byte[] labelBytes = label.getBytes(StandardCharsets.US_ASCII);
        byte[] data = new byte[labelBytes.length + hostNonce.length + agentNonce.length];
        System.arraycopy(labelBytes, 0, data, 0, labelBytes.length);
        System.arraycopy(hostNonce, 0, data, labelBytes.length, hostNonce.length);
        System.arraycopy(agentNonce, 0, data, labelBytes.length + hostNonce.length, agentNonce.length);
        return data;
    }

    private static void crypt(byte[] data, byte[] key, long sequence) {
        int offset = 0;
        int counter = 0;
        while (offset < data.length) {
            int[] state = {
                0x61707865, 0x3320646e, 0x79622d32, 0x6b206574,
                getIntLE(key, 0), getIntLE(key, 4), getIntLE(key, 8), getIntLE(key, 12),
                getIntLE(key, 16), getIntLE(key, 20), getIntLE(key, 24), getIntLE(key, 28),
                counter++, (int) sequence, (int) (sequence >>> 32), 0,
            };
            int[] working = state.clone();
            for (int round = 0; round < 10; round++) {
                quarterRound(working, 0, 4, 8, 12);
                quarterRound(working, 1, 5, 9, 13);
                quarterRound(working, 2, 6, 10, 14);
                quarterRound(working, 3, 7, 11, 15);
                quarterRound(working, 0, 5, 10, 15);
                quarterRound(working, 1, 6, 11, 12);
                quarterRound(working, 2, 7, 8, 13);
                quarterRound(working, 3, 4, 9, 14);
            }
            for (int i = 0; i < working.length; i++) {
                int word = working[i] + state[i];
                for (int byteIndex = 0; byteIndex < 4 && offset < data.length; byteIndex++, offset++) {
                    data[offset] ^= (byte) (word >>> (byteIndex * 8));
                }
            }
        }
    }

    private static int getIntLE(byte[] data, int offset) {
        return (data[offset] & 0xff) | ((data[offset + 1] & 0xff) << 8)
                | ((data[offset + 2] & 0xff) << 16) | (data[offset + 3] << 24);
    }

    private static int rotateLeft(int value, int bits) {
        return (value << bits) | (value >>> (32 - bits));
    }

    private static void quarterRound(int[] state, int a, int b, int c, int d) {
        state[a] += state[b];
        state[d] = rotateLeft(state[d] ^ state[a], 16);
        state[c] += state[d];
        state[b] = rotateLeft(state[b] ^ state[c], 12);
        state[a] += state[b];
        state[d] = rotateLeft(state[d] ^ state[a], 8);
        state[c] += state[d];
        state[b] = rotateLeft(state[b] ^ state[c], 7);
    }

    private static byte[] recordTag(byte[] key, int direction, long sequence, byte[] ciphertext) throws IOException {
        try {
            byte[] input = new byte[6 + 1 + 8 + 4 + ciphertext.length];
            System.arraycopy("record".getBytes(StandardCharsets.US_ASCII), 0, input, 0, 6);
            input[6] = (byte) direction;
            putLong(input, 7, sequence);
            putInt(input, 15, ciphertext.length);
            System.arraycopy(ciphertext, 0, input, 19, ciphertext.length);
            return hmac(key, input);
        } catch (Exception e) {
            throw new IOException("secure record authentication failed", e);
        }
    }

    private static void putLong(byte[] dst, int offset, long value) {
        for (int i = 0; i < 8; i++) {
            dst[offset + i] = (byte) (value >>> (56 - 8 * i));
        }
    }

    /** magic 小于 0 时只写 长度 + 文本；用于尚未建立安全记录层的初始化错误。 */
    private static void writeMessage(OutputStream out, int magic, String message) throws Exception {
        out.write(messageBytes(magic, message));
    }

    private static byte[] messageBytes(int magic, String message) {
        byte[] text = message.getBytes(StandardCharsets.UTF_8);
        int offset = magic < 0 ? 0 : 4;
        byte[] data = new byte[offset + 4 + text.length];
        if (magic >= 0) {
            putInt(data, 0, magic);
        }
        putInt(data, offset, text.length);
        System.arraycopy(text, 0, data, offset + 4, text.length);
        return data;
    }

    private static void putInt(byte[] dst, int offset, int value) {
        dst[offset] = (byte) (value >>> 24);
        dst[offset + 1] = (byte) (value >>> 16);
        dst[offset + 2] = (byte) (value >>> 8);
        dst[offset + 3] = (byte) value;
    }

    /** 经隐藏接口截取主显示屏（Android 12 ~ 13）。 */
    private static final class Capturer {
        private final Method getInternalDisplayToken;
        private final Constructor<?> newArgsBuilder;
        private final Method setSize;
        private final Method build;
        private final Method captureDisplay;
        private final Object displayManager;
        private final Method getDisplayInfo;
        private final Field logicalWidth;
        private final Field logicalHeight;
        private IBinder displayToken;
        private DirectReadback directReadback;

        int sourceWidth;
        int sourceHeight;

        Capturer() throws Exception {
            Class<?> surfaceControl = Class.forName("android.view.SurfaceControl");
            Class<?> args = Class.forName("android.view.SurfaceControl$DisplayCaptureArgs");
            Class<?> builder = Class.forName("android.view.SurfaceControl$DisplayCaptureArgs$Builder");
            getInternalDisplayToken = surfaceControl.getMethod("getInternalDisplayToken");
            newArgsBuilder = builder.getConstructor(IBinder.class);
            setSize = builder.getMethod("setSize", int.class, int.class);
            build = builder.getMethod("build");
            captureDisplay = surfaceControl.getMethod("captureDisplay", args);

            Class<?> displayManagerGlobal = Class.forName("android.hardware.display.DisplayManagerGlobal");
            displayManager = displayManagerGlobal.getMethod("getInstance").invoke(null);
            getDisplayInfo = displayManagerGlobal.getMethod("getDisplayInfo", int.class);
            Class<?> displayInfo = Class.forName("android.view.DisplayInfo");
            logicalWidth = displayInfo.getField("logicalWidth");
            logicalHeight = displayInfo.getField("logicalHeight");

            displayToken = requireToken();
            // 直接映射仅在已实测的 Android 12L 启用；其他版本仍走原来的位图读回。
            if (Build.VERSION.SDK_INT == 32) {
                try {
                    directReadback = new DirectReadback();
                } catch (Exception | LinkageError e) {
                    // 非必要优化不可用时静默回退，不能向无人读取的 shell 输出持续写日志。
                }
            }
        }

        private IBinder requireToken() throws Exception {
            IBinder token = (IBinder) getInternalDisplayToken.invoke(null);
            if (token == null) {
                throw new IllegalStateException("no internal display");
            }
            return token;
        }

        /** 按当前方向截图；短边大于 targetShortSide 时等比缩小到该值，由系统合成器完成缩放。 */
        void capture(int targetShortSide, Encoder encoder) throws Exception {
            Object info = getDisplayInfo.invoke(displayManager, 0);
            if (info == null) {
                throw new IllegalStateException("no display info");
            }
            sourceWidth = logicalWidth.getInt(info);
            sourceHeight = logicalHeight.getInt(info);
            int width = sourceWidth;
            int height = sourceHeight;
            final int shortSide = Math.min(width, height);
            if (targetShortSide > 0 && targetShortSide < shortSide) {
                width = (int) (((long) sourceWidth * targetShortSide + shortSide / 2) / shortSide);
                height = (int) (((long) sourceHeight * targetShortSide + shortSide / 2) / shortSide);
            }

            Object buffer = captureOnce(width, height);
            if (buffer == null) {
                // 显示设备重建后旧 token 失效，换一个再试一次
                displayToken = requireToken();
                buffer = captureOnce(width, height);
            }
            if (buffer == null) {
                throw new IllegalStateException("captureDisplay returned null");
            }
            Class<?> bufferClass = buffer.getClass();
            HardwareBuffer hardwareBuffer = (HardwareBuffer) bufferClass.getMethod("getHardwareBuffer").invoke(buffer);
            try {
                encoder.prepare(width, height);
                boolean mapped = false;
                if (directReadback != null && hardwareBuffer != null) {
                    try {
                        directReadback.read(hardwareBuffer, width, height, encoder.current);
                        mapped = true;
                    } catch (Exception | LinkageError e) {
                        // OEM 不支持映射或隐藏接口变动时，关闭该优化并用同一幅截图回退。
                        directReadback = null;
                    }
                }
                if (!mapped) {
                    Bitmap hardwareBitmap = null;
                    Bitmap bitmap = null;
                    try {
                        hardwareBitmap = (Bitmap) bufferClass.getMethod("asBitmap").invoke(buffer);
                        bitmap = hardwareBitmap != null ? hardwareBitmap.copy(Bitmap.Config.ARGB_8888, false) : null;
                        if (bitmap == null) {
                            throw new IllegalStateException("failed to read back the frame");
                        }
                        bitmap.copyPixelsToBuffer(IntBuffer.wrap(encoder.current));
                    } finally {
                        if (bitmap != null) {
                            bitmap.recycle();
                        }
                        if (hardwareBitmap != null) {
                            hardwareBitmap.recycle();
                        }
                    }
                }
                // 耗时由帧头回传给宿主记录，截图路径不写 shell 输出，避免日志背压卡住截图。
            } finally {
                if (hardwareBuffer != null) {
                    hardwareBuffer.close();
                }
            }
        }

        private Object captureOnce(int width, int height) throws Exception {
            Object builder = newArgsBuilder.newInstance(displayToken);
            setSize.invoke(builder, width, height);
            return captureDisplay.invoke(null, build.invoke(builder));
        }
    }

    /** 通过 Android 12L 的系统映射辅助接口直接读截图缓冲区，不另建软件位图。 */
    private static final class DirectReadback {
        private final Method create;
        private final Method initialize;
        private final Method unlock;
        private final Method destroy;

        DirectReadback() throws Exception {
            Class<?> graphicBuffer = Class.forName("android.graphics.GraphicBuffer");
            Class<?> imageReader = Class.forName("android.media.ImageReader");
            create = graphicBuffer.getDeclaredMethod("createFromHardwareBuffer", HardwareBuffer.class);
            initialize = imageReader.getDeclaredMethod("initializeImagePlanes", int.class, graphicBuffer,
                    int.class, int.class, long.class, int.class, int.class, Rect.class);
            unlock = imageReader.getDeclaredMethod("unlockGraphicBuffer", graphicBuffer);
            destroy = graphicBuffer.getDeclaredMethod("destroy");
            create.setAccessible(true);
            initialize.setAccessible(true);
            unlock.setAccessible(true);
            destroy.setAccessible(true);
        }

        void read(HardwareBuffer buffer, int width, int height, int[] pixels) throws Exception {
            if (buffer.getFormat() != HardwareBuffer.RGBA_8888
                    || buffer.getWidth() != width || buffer.getHeight() != height
                    || (buffer.getUsage() & HardwareBuffer.USAGE_PROTECTED_CONTENT) != 0
                    || (buffer.getUsage() & HardwareBuffer.USAGE_CPU_READ_OFTEN) == 0) {
                throw new IllegalStateException("unsupported capture buffer");
            }
            Object graphicBuffer = create.invoke(null, buffer);
            if (graphicBuffer == null) {
                throw new IllegalStateException("cannot wrap capture buffer");
            }
            boolean locked = false;
            try {
                // 同步 captureDisplay 的 JNI 已等待输入 fence，故这里的 fence fd 为 -1。
                Image.Plane[] planes = (Image.Plane[]) initialize.invoke(null, 1, graphicBuffer, -1,
                        PixelFormat.RGBA_8888, 0L, 0, 0, new Rect(0, 0, width, height));
                locked = true;
                if (planes == null || planes.length != 1 || planes[0].getPixelStride() != 4) {
                    throw new IllegalStateException("unexpected capture planes");
                }
                final int rowStride = planes[0].getRowStride();
                ByteBuffer bytes = planes[0].getBuffer().duplicate().order(ByteOrder.LITTLE_ENDIAN);
                final long required = (long) bytes.position() + (long) (height - 1) * rowStride + (long) width * 4;
                if (rowStride % 4 != 0 || rowStride < (long) width * 4 || required > bytes.limit()) {
                    throw new IllegalStateException("invalid capture plane bounds");
                }
                IntBuffer ints = bytes.asIntBuffer();
                for (int y = 0; y < height; y++) {
                    // 只取有效像素，跳过每行末尾 padding；RGBA 小端布局与旧 copyPixelsToBuffer 一致。
                    ints.position(y * (rowStride / 4));
                    ints.get(pixels, y * width, width);
                }
            } finally {
                try {
                    if (locked) {
                        unlock.invoke(null, graphicBuffer);
                    }
                } finally {
                    destroy.invoke(graphicBuffer);
                }
            }
        }
    }

    /** 把一帧编码为 帧头 + BGR 负载，并记住它作为下一帧的比较基准。 */
    private static final class Encoder {
        byte[] buffer = new byte[0];

        private int[] current = new int[0];
        private int[] previous = new int[0];
        private boolean[] dirty = new boolean[0];
        private int width;
        private int height;
        private boolean havePrevious;

        void prepare(int w, int h) {
            if (w != width || h != height) {
                width = w;
                height = h;
                final int pixels = w * h;
                final int tiles = ((w + TILE - 1) / TILE) * ((h + TILE - 1) / TILE);
                current = new int[pixels];
                previous = new int[pixels];
                dirty = new boolean[tiles];
                buffer = new byte[HEADER_SIZE + (tiles + 7) / 8 + pixels * 3];
                havePrevious = false;
            }
        }

        int encodePixels(int sourceWidth, int sourceHeight, int requestFlags) {
            final int w = width;
            final int h = height;
            final int pixels = w * h;
            final int tilesX = (w + TILE - 1) / TILE;
            final int tilesY = (h + TILE - 1) / TILE;
            final int tiles = tilesX * tilesY;
            final int bitmapSize = (tiles + 7) / 8;

            boolean keyframe = !havePrevious || (requestFlags & REQ_FLAG_KEYFRAME) != 0;
            final int[] cur = current;
            final int[] prev = previous;

            int dirtyCount = tiles;
            if (!keyframe) {
                dirtyCount = 0;
                for (int ty = 0; ty < tilesY; ty++) {
                    final int y0 = ty * TILE;
                    final int y1 = Math.min(h, y0 + TILE);
                    for (int tx = 0; tx < tilesX; tx++) {
                        final int x0 = tx * TILE;
                        final int x1 = Math.min(w, x0 + TILE);
                        boolean changed = false;
                        for (int y = y0; y < y1 && !changed; y++) {
                            final int row = y * w;
                            for (int i = row + x0, end = row + x1; i < end; i++) {
                                if (cur[i] != prev[i]) {
                                    changed = true;
                                    break;
                                }
                            }
                        }
                        dirty[ty * tilesX + tx] = changed;
                        if (changed) {
                            dirtyCount++;
                        }
                    }
                }
                // 接近全屏变化时才发送整帧；过早切换会把未变化的区域也发出，放大传输延迟
                keyframe = dirtyCount * 10 > tiles * 9;
                if (keyframe) {
                    dirtyCount = tiles;
                }
            }

            final byte[] dst = buffer;
            int pos = HEADER_SIZE;
            if (keyframe) {
                for (int i = 0; i < pixels; i++) {
                    // 位图内存为 RGBA 字节序，小端下 int 的低字节是 R
                    final int v = cur[i];
                    dst[pos] = (byte) (v >>> 16);
                    dst[pos + 1] = (byte) (v >>> 8);
                    dst[pos + 2] = (byte) v;
                    pos += 3;
                }
            } else {
                for (int i = 0; i < bitmapSize; i++) {
                    dst[pos + i] = 0;
                }
                final int bitmapStart = pos;
                pos += bitmapSize;
                for (int ty = 0; ty < tilesY; ty++) {
                    final int y0 = ty * TILE;
                    final int y1 = Math.min(h, y0 + TILE);
                    for (int tx = 0; tx < tilesX; tx++) {
                        final int index = ty * tilesX + tx;
                        if (!dirty[index]) {
                            continue;
                        }
                        dst[bitmapStart + (index >> 3)] |= (byte) (1 << (index & 7));
                        final int x0 = tx * TILE;
                        final int x1 = Math.min(w, x0 + TILE);
                        for (int y = y0; y < y1; y++) {
                            final int row = y * w;
                            for (int i = row + x0, end = row + x1; i < end; i++) {
                                final int v = cur[i];
                                dst[pos] = (byte) (v >>> 16);
                                dst[pos + 1] = (byte) (v >>> 8);
                                dst[pos + 2] = (byte) v;
                                pos += 3;
                            }
                        }
                    }
                }
            }

            int frameFlags = keyframe ? FRAME_FLAG_KEYFRAME : 0;
            int checksum = 0;
            if ((requestFlags & REQ_FLAG_CHECKSUM) != 0) {
                frameFlags |= FRAME_FLAG_CHECKSUM;
                for (int i = 0; i < pixels; i++) {
                    checksum = checksum * 31 + (cur[i] & 0xffffff);
                }
            }

            putInt(dst, 0, MAGIC_FRAME);
            putInt(dst, 4, w);
            putInt(dst, 8, h);
            putInt(dst, 12, sourceWidth);
            putInt(dst, 16, sourceHeight);
            putInt(dst, 20, frameFlags);
            putInt(dst, 24, TILE);
            putInt(dst, 28, dirtyCount);
            putInt(dst, 32, pos - HEADER_SIZE);
            // 36、40 为截图与编码耗时（微秒），由调用方填写
            putInt(dst, 44, checksum);

            current = prev;
            previous = cur;
            havePrevious = true;
            return pos;
        }
    }
}
