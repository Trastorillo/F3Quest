// WebSocket con lo que trae Windows (WinHTTP), para que f3info hable con un servidor de salas de verdad
#include "relay_pc.h"

#define NOMINMAX
#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace {
using f3net::Pipe;

struct Line {
    std::mutex m;
    std::condition_variable wake;
    std::deque<Pipe::Message> in;
    std::deque<std::vector<uint8_t>> out;
    Pipe::State state = Pipe::State::kOpening;
    int why = 0;
    bool ending = false;
};
std::wstring wide(const std::string& s) { return {s.begin(), s.end()}; }

void work(std::shared_ptr<Line> l, std::string url, std::string role, std::string key) {
    const bool safe = url.compare(0, 4, "wss:") == 0;
    std::string rest = url.substr(url.find("//") + 2), path = rest.substr(rest.find('/')), host = rest.substr(0, rest.find('/'));
    INTERNET_PORT port = safe ? 443 : 80;
    if (const size_t c = host.find(':'); c != std::string::npos) port = INTERNET_PORT(std::stoi(host.substr(c + 1))), host.resize(c);
    int why = 0;
    HINTERNET s = WinHttpOpen(L"F3Quest", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0), c = nullptr, r = nullptr, ws = nullptr;
    if (s) c = WinHttpConnect(s, wide(host).c_str(), port, 0);
    if (c) r = WinHttpOpenRequest(c, L"GET", wide(path).c_str(), nullptr, nullptr, nullptr, safe ? WINHTTP_FLAG_SECURE : 0);
    const std::wstring head = wide("X-F3-Role: " + role + "\r\nX-F3-Key: " + key);
    if (r && WinHttpSetOption(r, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) &&
        WinHttpSendRequest(r, head.c_str(), DWORD(-1), nullptr, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
        DWORD code = 0, n = sizeof code;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &n, nullptr);
        if (code == 101) ws = WinHttpWebSocketCompleteUpgrade(r, 0);
        else why = int(code);
    }
    if (ws) {
        { std::lock_guard<std::mutex> g(l->m); l->state = Pipe::State::kOpen; }
        std::thread writer([&] {
            for (;;) {
                std::vector<uint8_t> b;
                {
                    std::unique_lock<std::mutex> g(l->m);
                    l->wake.wait(g, [&] { return l->ending || !l->out.empty(); });
                    if (l->out.empty()) break;
                    b = std::move(l->out.front()), l->out.pop_front();
                }
                if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE, b.data(), DWORD(b.size()))) break;
            }
            WinHttpWebSocketShutdown(ws, 1000, nullptr, 0);
        });
        std::vector<uint8_t> buf(65536), whole;
        for (;;) {
            DWORD n = 0;
            WINHTTP_WEB_SOCKET_BUFFER_TYPE t;
            if (WinHttpWebSocketReceive(ws, buf.data(), DWORD(buf.size()), &n, &t) || t == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) break;
            whole.insert(whole.end(), buf.begin(), buf.begin() + long(n));
            if (t == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE || t == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE) continue;
            std::lock_guard<std::mutex> g(l->m);
            l->in.push_back({t == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, std::move(whole)});
            whole.clear();
        }
        { std::lock_guard<std::mutex> g(l->m); l->ending = true; }
        l->wake.notify_all();
        writer.join();
    }
    for (HINTERNET h : {ws, r, c, s})
        if (h) WinHttpCloseHandle(h);
    std::lock_guard<std::mutex> g(l->m);
    l->state = Pipe::State::kClosed, l->why = why;
}

struct WebPipe : Pipe {
    std::shared_ptr<Line> l;
    ~WebPipe() override { close(); }
    void open(const std::string& url, const std::string& role, const std::string& key) override {
        close();
        l = std::make_shared<Line>();
        std::thread(work, l, url, role, key).detach();
    }
    void close() override {
        if (!l) return;
        { std::lock_guard<std::mutex> g(l->m); l->ending = true; }
        l->wake.notify_all();
        l.reset();
    }
    State state() override {
        if (!l) return State::kClosed;
        std::lock_guard<std::mutex> g(l->m);
        return l->state;
    }
    int why() override {
        if (!l) return 0;
        std::lock_guard<std::mutex> g(l->m);
        return l->why;
    }
    bool send(const std::vector<uint8_t>& b) override {
        if (state() != State::kOpen) return false;
        { std::lock_guard<std::mutex> g(l->m); l->out.push_back(b); }
        l->wake.notify_all();
        return true;
    }
    bool receive(Message& m) override {
        if (!l) return false;
        std::lock_guard<std::mutex> g(l->m);
        if (l->in.empty()) return false;
        m = std::move(l->in.front());
        l->in.pop_front();
        return true;
    }
};
}  // namespace

std::unique_ptr<f3net::Pipe> makeWebPipe() { return std::make_unique<WebPipe>(); }
