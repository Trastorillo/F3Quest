package io.f3quest;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.ArrayDeque;
import java.util.Base64;

import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

/**
 * Conexión con el servidor de salas del cooperativo (servidor/salas.js): un WebSocket (RFC 6455) sobre la conexión segura que
 * trae Android, sin bibliotecas. Lo maneja el código nativo (relay_android.cpp) y nada de lo que él llama espera. No usa nada
 * de Android, para poder probarlo en el PC (servidor/prueba).
 */
public final class RelaySocket {
    public static final int CLOSED = 0, OPENING = 1, OPEN = 2;
    private static final int CONNECT = 8000;      // ms
    private static final int PING = 2000;
    private static final int DEAF = 7000;         // ms sin oír nada, ni la respuesta a los pings: se ha cortado
    private static final int BIGGEST = 1 << 16;   // bytes por mensaje
    private static final int WAITING_OUT = 256 << 10, WAITING_IN = 8 << 20;

    private static final class Refused extends IOException {
        final int code;
        Refused(int code) { super("HTTP " + code); this.code = code; }
    }

    /** Un intento de conexión: al abrir otro, los hilos de este ya no tocan nada. */
    private final class Line {
        Socket socket;
        boolean ending;                                     // cerrar cuando salga lo pendiente
        final ArrayDeque<byte[]> out = new ArrayDeque<>();  // tramas ya hechas
        int outBytes;
    }

    private final SecureRandom random = new SecureRandom();
    private final ArrayDeque<byte[]> in = new ArrayDeque<>();
    private int inBytes;
    private Line line;
    private int state = CLOSED, why;

    public synchronized void open(String url, String role, String key) {
        close();
        in.clear();
        inBytes = 0;
        why = 0;
        state = OPENING;
        Line l = line = new Line();
        thread("salas", () -> run(l, url, role, key));
    }

    /** Se cierra después de enviar lo pendiente. */
    public synchronized void close() {
        Line l = line;
        line = null;
        state = CLOSED;
        if (l == null) return;
        synchronized (l) {
            l.ending = true;
            l.notifyAll();
        }
    }

    public synchronized int state() { return state; }

    /** Cerrada: lo que ha contestado el servidor (404, 409...), o 0 si ha sido la red. */
    public synchronized int why() { return why; }

    /** false: hay demasiado esperando a salir, y este se pierde. */
    public boolean send(byte[] data) {
        Line l;
        synchronized (this) {
            if (state != OPEN) return false;
            l = line;
        }
        return queue(l, 2, data);
    }

    /** El siguiente mensaje, o null. El primer byte dice si es texto (1) o no (0). */
    public synchronized byte[] receive() {
        byte[] m = in.poll();
        if (m != null) inBytes -= m.length;
        return m;
    }

    private static void thread(String name, Runnable r) {
        Thread t = new Thread(r, name);
        t.setDaemon(true);
        t.start();
    }

    private static void shut(Socket s) {
        try {
            if (s != null) s.close();
        } catch (IOException e) { /* da igual */ }
    }

    private void run(Line l, String url, String role, String key) {
        int code = 0;
        try {
            DataInputStream from = connect(l, URI.create(url), role, key);
            synchronized (this) {
                if (line == l) state = OPEN;
            }
            thread("salas-envia", () -> write(l));
            read(l, from);
        } catch (Refused e) {
            code = e.code;
        } catch (IOException | RuntimeException e) {
            // La red: code se queda en 0
        }
        shut(l.socket);
        synchronized (l) {
            l.ending = true;
            l.out.clear();
            l.notifyAll();
        }
        synchronized (this) {
            if (line != l) return;
            line = null;
            state = CLOSED;
            why = code;
        }
    }

    private DataInputStream connect(Line l, URI at, String role, String key) throws IOException {
        boolean safe = "wss".equals(at.getScheme());
        if (!safe && !"ws".equals(at.getScheme()) || at.getHost() == null) throw new IOException("address");
        int port = at.getPort() > 0 ? at.getPort() : safe ? 443 : 80;
        Socket s = new Socket();
        l.socket = s;
        s.connect(new InetSocketAddress(at.getHost(), port), CONNECT);
        s.setTcpNoDelay(true);
        s.setSoTimeout(DEAF);
        if (safe) {
            SSLSocket t = (SSLSocket) ((SSLSocketFactory) SSLSocketFactory.getDefault()).createSocket(s, at.getHost(), port, true);
            l.socket = t;
            SSLParameters p = t.getSSLParameters();
            p.setEndpointIdentificationAlgorithm("HTTPS");  // que el certificado sea de ese servidor: solo, no se comprueba
            t.setSSLParameters(p);
            t.startHandshake();
            s = t;
        }
        byte[] nonce = new byte[16];
        random.nextBytes(nonce);
        String mine = Base64.getEncoder().encodeToString(nonce);
        String ask = "GET " + at.getRawPath() + " HTTP/1.1\r\nHost: " + at.getHost() + (at.getPort() > 0 ? ":" + port : "")
            + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + mine
            + "\r\nUser-Agent: F3Quest\r\nX-F3-Role: " + role + "\r\nX-F3-Key: " + key + "\r\n\r\n";
        OutputStream to = s.getOutputStream();
        to.write(ask.getBytes(StandardCharsets.US_ASCII));
        to.flush();
        DataInputStream from = new DataInputStream(new BufferedInputStream(s.getInputStream(), 1 << 15));
        String[] first = header(from).split(" ");
        int code = 0;
        try {
            if (first.length > 1 && first[0].startsWith("HTTP/1.")) code = Integer.parseInt(first[1]);
        } catch (NumberFormatException e) { /* no es una respuesta */ }
        String accept = "";
        for (String h; !(h = header(from)).isEmpty(); ) {
            int colon = h.indexOf(':');
            if (colon > 0 && h.substring(0, colon).trim().equalsIgnoreCase("Sec-WebSocket-Accept")) accept = h.substring(colon + 1).trim();
        }
        if (code != 101) throw new Refused(code);
        if (!accept.equals(answer(mine))) throw new IOException("accept");
        return from;
    }

    private static String answer(String key) throws IOException {
        try {
            byte[] h = MessageDigest.getInstance("SHA-1").digest((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").getBytes(StandardCharsets.US_ASCII));
            return Base64.getEncoder().encodeToString(h);
        } catch (java.security.NoSuchAlgorithmException e) {
            throw new IOException(e);
        }
    }

    private static String header(DataInputStream from) throws IOException {
        StringBuilder s = new StringBuilder();
        for (int c; (c = from.readUnsignedByte()) != '\n'; ) {
            if (s.length() > 8192) throw new IOException("header");
            if (c != '\r') s.append((char) c);
        }
        return s.toString();
    }

    private void read(Line l, DataInputStream from) throws IOException {
        ByteArrayOutputStream whole = new ByteArrayOutputStream();
        int kind = 0;
        while (true) {
            int a = from.readUnsignedByte(), b = from.readUnsignedByte(), op = a & 15;
            long n = b & 127;
            if (n == 126) n = from.readUnsignedShort();
            else if (n == 127) n = from.readLong();
            if ((b & 128) != 0 || (a & 0x70) != 0 || n < 0 || n + whole.size() > BIGGEST) throw new IOException("frame");
            byte[] data = new byte[(int) n];
            from.readFully(data);
            if (op == 8) {
                queue(l, 8, data.length >= 2 ? new byte[] {data[0], data[1]} : new byte[0]);
                return;
            }
            if (op == 9) queue(l, 10, data);
            if (op > 2) continue;
            if (op != 0) kind = op;
            whole.write(data, 0, data.length);
            if ((a & 128) == 0) continue;
            byte[] m = new byte[whole.size() + 1];
            m[0] = (byte) (kind == 1 ? 1 : 0);
            System.arraycopy(whole.toByteArray(), 0, m, 1, whole.size());
            whole.reset();
            synchronized (this) {
                if (line != l) return;
                // El juego parado mucho rato (gafas dormidas): se queda con lo último
                while (inBytes + m.length > WAITING_IN && !in.isEmpty()) inBytes -= in.poll().length;
                in.add(m);
                inBytes += m.length;
            }
        }
    }

    private boolean queue(Line l, int op, byte[] data) {
        int head = data.length < 126 ? 2 : 4;
        if (data.length > 0xFFFF) return false;
        byte[] f = new byte[head + 4 + data.length], mask = new byte[4];
        random.nextBytes(mask);
        f[0] = (byte) (0x80 | op);
        f[1] = (byte) (0x80 | (head == 2 ? data.length : 126));
        if (head == 4) {
            f[2] = (byte) (data.length >> 8);
            f[3] = (byte) data.length;
        }
        System.arraycopy(mask, 0, f, head, 4);
        for (int i = 0; i < data.length; ++i) f[head + 4 + i] = (byte) (data[i] ^ mask[i & 3]);
        synchronized (l) {
            if (l.ending || l.outBytes + f.length > WAITING_OUT) return false;
            l.out.add(f);
            l.outBytes += f.length;
            l.notifyAll();
        }
        return true;
    }

    private void write(Line l) {
        try {
            OutputStream to = l.socket.getOutputStream();
            long pingAt = System.nanoTime() + PING * 1000000L;
            while (true) {
                byte[] f;
                boolean over = false;
                synchronized (l) {
                    long left;
                    while (l.out.isEmpty() && !l.ending && (left = (pingAt - System.nanoTime()) / 1000000L) > 0) l.wait(left);
                    f = l.out.poll();
                    if (f != null) l.outBytes -= f.length;
                    else over = l.ending;
                }
                if (over) {
                    to.write(new byte[] {(byte) 0x88, (byte) 0x82, 0, 0, 0, 0, 3, (byte) 0xE8});  // 1000: adiós
                    to.flush();
                    break;
                }
                if (f != null) to.write(f);
                if (System.nanoTime() >= pingAt) {
                    pingAt = System.nanoTime() + PING * 1000000L;
                    to.write(new byte[] {(byte) 0x89, (byte) 0x80, 0, 0, 0, 0});
                }
                to.flush();
            }
        } catch (IOException | InterruptedException | RuntimeException e) {
            // Lo ve quien lee
        }
        shut(l.socket);
    }
}
