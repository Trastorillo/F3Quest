import io.f3quest.RelaySocket;

import java.util.Arrays;

/** La conexión de las gafas (RelaySocket) contra las salas, en el PC. Cómo se lanza: servidor/LEEME.md. */
public class Prueba {
    static int bad;
    static void check(boolean ok, String what) {
        System.out.println((ok ? "  bien  " : "  MAL   ") + what);
        if (!ok) ++bad;
    }
    interface Test { boolean ok(); }
    static boolean until(int ms, Test t) throws Exception {
        for (long end = System.currentTimeMillis() + ms; System.currentTimeMillis() < end; Thread.sleep(5)) if (t.ok()) return true;
        return t.ok();
    }
    static byte[] next(RelaySocket s) throws Exception {
        byte[][] m = new byte[1][];
        until(3000, () -> (m[0] = s.receive()) != null);
        return m[0];
    }
    static boolean word(RelaySocket s, String w) throws Exception {
        byte[] m = next(s);
        return m != null && m[0] == 1 && new String(m, 1, m.length - 1, "US-ASCII").split(" ")[0].equals(w);  // "here <quién>"
    }
    static byte[] bytes(int n, int seed) {
        byte[] b = new byte[n];
        new java.util.Random(seed).nextBytes(b);
        b[0] &= 1;  // como el canal, que es lo primero de cada mensaje del juego: 3 es la ficha, y se la queda el servidor
        return b;
    }
    static boolean arrives(RelaySocket to, byte[] what) throws Exception {
        byte[] m = next(to);
        return m != null && m[0] == 0 && Arrays.equals(Arrays.copyOfRange(m, 1, m.length), what);
    }

    public static void main(String[] a) throws Exception {
        String room = a[0] + "/room/BCDFH", k1 = "0123456789abcdef".repeat(4), k2 = k1.replace('0', 'f');
        RelaySocket host = new RelaySocket(), guest = new RelaySocket(), third = new RelaySocket();
        guest.open(room, "guest", k2);
        check(guest.state() == RelaySocket.OPENING, "abrir no espera");
        check(until(9000, () -> guest.state() == RelaySocket.CLOSED) && guest.why() == 404, "sin nadie en la sala: " + guest.why());
        host.open(room, "host", k1);
        check(until(9000, () -> host.state() == RelaySocket.OPEN), "se abre");
        guest.open(room, "guest", k2);
        check(until(9000, () -> guest.state() == RelaySocket.OPEN) && word(guest, "here") && word(host, "here"), "entra el otro, y los dos lo saben");
        third.open(room, "guest", k1);
        check(until(9000, () -> third.state() == RelaySocket.CLOSED) && third.why() == 409, "un tercero, no: " + third.why());
        third.open(room, "host", k2);
        check(until(9000, () -> third.state() == RelaySocket.CLOSED) && third.why() == 409, "ni otro que abra con ese código: " + third.why());
        boolean ok = true;
        for (int n : new int[] {1, 125, 126, 127, 1000, 16000}) {
            ok &= host.send(bytes(n, n)) && arrives(guest, bytes(n, n));
            ok &= guest.send(bytes(n, -n)) && arrives(host, bytes(n, -n));
        }
        check(ok, "mensajes de 1 a 16.000 bytes, en los dos sentidos");
        for (int i = 0; i < 200; ++i) host.send(bytes(300, i));
        for (int i = 0; i < 200; ++i) ok &= arrives(guest, bytes(300, i));
        check(ok, "200 seguidos, todos y en orden");
        Thread.sleep(9000);
        check(host.state() == RelaySocket.OPEN && guest.state() == RelaySocket.OPEN && host.receive() == null, "9 s sin decir nada, y siguen");
        guest.open(room, "guest", k2);
        check(until(9000, () -> guest.state() == RelaySocket.OPEN) && word(guest, "here"), "vuelve a entrar con su clave");
        check(until(3000, () -> host.receive() != null) && host.send(bytes(50, 1)) && arrives(guest, bytes(50, 1)), "y sigue hablando");
        host.send(bytes(77, 7));
        host.close();
        check(arrives(guest, bytes(77, 7)) && word(guest, "gone"), "al irse, sale lo último que dijo y se avisa");
        check(host.state() == RelaySocket.CLOSED && !host.send(bytes(5, 5)), "cerrada no envía");
        third.open(a[0] + "/public/00000001-5", "guest", k1);
        check(word(third, "") && until(3000, () -> third.state() == RelaySocket.CLOSED), "la lista de balizas públicas: llega, vacía, y se cierra");
        guest.close();
        host.open("ws://localhost:1/room/BCDFG", "host", k1);
        check(until(9000, () -> host.state() == RelaySocket.CLOSED) && host.why() == 0, "sin servidor: " + host.why());
        // Certificados: uno bueno llega hasta el servidor (que no es de salas); los malos, no
        if (a.length > 1) {
            host.open("wss://example.com/room/BCDFG", "host", k1);
            check(until(12000, () -> host.state() == RelaySocket.CLOSED) && host.why() >= 200, "conexión segura con un certificado bueno: " + host.why());
            for (String s : new String[] {"wrong.host.badssl.com", "self-signed.badssl.com", "expired.badssl.com"}) {
                host.open("wss://" + s + "/", "host", k1);
                check(until(12000, () -> host.state() == RelaySocket.CLOSED) && host.why() == 0, "no se fía de " + s);
            }
        }
        System.out.println(bad == 0 ? "todo bien" : bad + " fallos");
        System.exit(bad == 0 ? 0 : 1);
    }
}
