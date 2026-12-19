"""Private NeonBTL test board. Only loopback TCP is reachable. Fixed UTC test vector."""
PREAMBLE = r'''
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
namespace {
int testSocket = -1;
void testDisconnect() {
    if (testSocket >= 0) ::close(testSocket);
    testSocket = -1;
}
}
'''

POLL = r'''
    if (outgoing.empty() && testSocket >= 0) {
        std::vector<uint8_t> event(318, 0); // deliberately split sectors
        auto n = ::recv(testSocket, event.data()+1, event.size()-1, MSG_DONTWAIT);
        auto self = const_cast<ArgonPlay*>(this);
        if (n > 0) {
            event.resize(n+1);
            self->queueFrame(1, 0303, event);
        } else if (!n || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            self->queueFrame(1, 0304, {0, uint8_t(n ? 1 : 0)});
            testDisconnect();
        }
    }
'''

DISPATCH = r'''
        } else if (service == 1) {
            if (command == 6) {
                queueFrame(1, 0206, {Ok});
                std::vector<uint8_t> event{uint8_t(count ? 7 : 0)};
                append32(event, 1798756200u); // 2026-12-31 22:30 UTC
                queueFrame(1, 0306, event);
                return;
            } else if (command == 2 && count == 12 && args[0] == 0 &&
                       !memcmp(args+3, "127.0.0.1", 9) && testSocket < 0) {
                sockaddr_in addr{};
                addr.sin_family = AF_INET;
                addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                addr.sin_port = htons(args[1] | args[2] << 8);
                testSocket = ::socket(AF_INET, SOCK_STREAM, 0);
                queueFrame(1, 0202, {Ok,0});
                if (::connect(testSocket, (sockaddr*)&addr, sizeof(addr))) {
                    testDisconnect();
                    queueFrame(1, 0304, {0,1});
                } else queueFrame(1, 0302, {0});
                return;
            } else if (command == 3 && count >= 2 && !args[0] && testSocket >= 0) {
                if (::send(testSocket, args+1, count-1, 0) != count-1)
                    response[0] = IoError;
            } else if (command == 4 && count == 1 && !args[0]) testDisconnect();
            else response[0] = Invalid;
'''


def model(source, target):
    code = source.read_text(encoding="utf-8-sig")
    for marker, extra, before in [
        ("uint8_t ArgonPlay::status() const\n{", POLL, False),
        ("void ArgonPlay::reset()\n{", "\n    testDisconnect();", False),
        ("        } else if (service != Play) {", DISPATCH, True),
    ]:
        assert code.count(marker) == 1, marker
        code = code.replace(marker, extra + marker if before else marker + extra)
    services = "0, 8, 2, 0, 2, Play, 2};"
    assert code.count(services) == 1
    code = code.replace(services, "0, 8, 3, 0, 2, 1, 2, Play, 2};")
    target.write_text(PREAMBLE + code)
