#!/usr/bin/env python3
"""Проверяет переполнение очереди приёма и доставку результата DNS."""
import subprocess
import tempfile
from pathlib import Path
from smoke_helpers import extract_function_body

SOURCE = Path(__file__).resolve().parents[1] / 'libraries/Async_TCP/src/AsyncTCP.cpp'
source = SOURCE.read_text()
sigs = ['int8_t AsyncTCP_detail::tcp_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *pb, int8_t err)',
        'static void _tcp_dns_found(const char *name, ip_addr_t *ipaddr, void *arg)',
        'void AsyncTCP_detail::handle_async_event(lwip_tcp_event_packet_t *e)']
code = r'''
#include <cstdint>
#include <cstring>
#include <new>
#include <deque>
#include <cstdio>
#define ERR_OK 0
#define ERR_MEM -1
#define CONFIG_ASYNC_TCP_QUEUE_SIZE 2
#define async_tcp_log_e(...) ((void)0)
struct tcp_pcb {}; struct pbuf { int value; }; using ip_addr_t = int;
enum { LWIP_TCP_RECV, LWIP_TCP_FIN, LWIP_TCP_SENT, LWIP_TCP_POLL, LWIP_TCP_ERROR, LWIP_TCP_CONNECTED, LWIP_TCP_ACCEPT, LWIP_TCP_DNS };
class AsyncClient; class AsyncServer;
struct lwip_tcp_event_packet_t {
 int event; AsyncClient *client;
 union { struct {tcp_pcb *pcb; pbuf *pb; int8_t err;} recv; struct {tcp_pcb *pcb; int8_t err;} fin; struct {tcp_pcb *pcb; uint16_t len;} sent; struct {tcp_pcb *pcb;} poll; struct {int8_t err;} error; struct {tcp_pcb *pcb; int8_t err;} connected; struct {AsyncServer *server;} accept; struct {const char *name; ip_addr_t addr; bool has_addr;} dns; };
 lwip_tcp_event_packet_t(int e, AsyncClient *c):event(e),client(c) {}
};
class AsyncClient { public:
 int received=0, fins=0, dns=0, addr=0;
 void _recv(tcp_pcb*, pbuf *p, int8_t) { received += p->value; }
 void _fin(tcp_pcb*, int8_t) { ++fins; }
 void _dns_found(ip_addr_t *p) { dns = p ? 1 : -1; if(p) addr=*p; }
 void _sent(tcp_pcb*, uint16_t) {} void _poll(tcp_pcb*) {} void _error(int8_t) {} void _connected(tcp_pcb*, int8_t) {}
};
class AsyncServer {public: void _accepted(AsyncClient*) {} };
struct Queue : std::deque<lwip_tcp_event_packet_t*> {} _async_queue;
struct queue_mutex_guard {};
static void _send_async_event(lwip_tcp_event_packet_t *e) { _async_queue.push_back(e); }
static void _free_event(lwip_tcp_event_packet_t *e) { delete e; }
class AsyncTCP_detail {public: static int8_t tcp_recv(void*, tcp_pcb*, pbuf*, int8_t); static void handle_async_event(lwip_tcp_event_packet_t*);};
'''
for sig in sigs:
    code += '\n' + sig + ' {' + extract_function_body(source, sig) + '}\n'
code += r'''
static void run() { auto e=_async_queue.front(); _async_queue.pop_front(); AsyncTCP_detail::handle_async_event(e); }
#define CHECK(x, msg) do { if (!(x)) { std::fprintf(stderr, "FAIL: %s\n", msg); return 1; } } while(0)
int main() {
 AsyncClient c; tcp_pcb pcb; pbuf a{3}, b{7}, retry{11};
 CHECK(AsyncTCP_detail::tcp_recv(&c,&pcb,&a,0)==ERR_OK,"first buffer rejected");
 CHECK(AsyncTCP_detail::tcp_recv(&c,&pcb,&b,0)==ERR_OK,"second buffer rejected");
 CHECK(AsyncTCP_detail::tcp_recv(&c,&pcb,&retry,0)==ERR_MEM,"full queue accepted data");
 CHECK(_async_queue.size()==2 && retry.value==11,"rejected buffer modified");
 CHECK(AsyncTCP_detail::tcp_recv(&c,&pcb,nullptr,0)==ERR_OK,"FIN rejected at limit");
 run(); run(); run(); CHECK(c.received==10 && c.fins==1,"data or FIN lost");
 CHECK(AsyncTCP_detail::tcp_recv(&c,&pcb,&retry,0)==ERR_OK,"retry rejected after drain"); run(); CHECK(c.received==21,"retry data lost");
 int ip=123; _tcp_dns_found("one",&ip,&c); run(); CHECK(c.dns==1 && c.addr==123,"DNS address lost");
 _tcp_dns_found("two",nullptr,&c); run(); CHECK(c.dns==-1,"DNS failure lost");
}
'''
def execute(program: str, should_pass: bool, expected: str = "") -> None:
    with tempfile.TemporaryDirectory() as d:
        cpp = Path(d) / 'test.cpp'; exe = Path(d) / 'test'
        cpp.write_text(program)
        subprocess.run(['g++', '-std=c++17', str(cpp), '-o', str(exe)], check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        if should_pass:
            if result.returncode:
                raise AssertionError(result.stderr)
        elif result.returncode == 0 or expected not in result.stderr:
            raise AssertionError(f'mutation was not detected by {expected}: {result.stderr}')

execute(code, True)
for old, new, expected in (
    ('pb && _async_queue.size() >= CONFIG_ASYNC_TCP_QUEUE_SIZE', 'false', 'full queue accepted data'),
    ('pb && _async_queue.size() >= CONFIG_ASYNC_TCP_QUEUE_SIZE', '_async_queue.size() >= CONFIG_ASYNC_TCP_QUEUE_SIZE', 'FIN rejected at limit'),
    ('e->dns.has_addr ? &e->dns.addr : nullptr', '&e->dns.addr', 'DNS failure lost'),
    ('e->dns.has_addr = ipaddr != nullptr;', 'e->dns.has_addr = false;', 'DNS address lost'),
):
    if old not in code:
        raise AssertionError(f'mutation target missing: {old}')
    execute(code.replace(old, new, 1), False, expected)
print('OK: TCP queue limit, DNS and mutations')
