#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <poll.h>
#include <set>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include <netinet/in.h>
#include <sys/socket.h>

#include "common/types.h"
#include "exchange/market_data/market_update.h"
#include "exchange/order_server/client_request.h"
#include "exchange/order_server/client_response.h"

namespace {
using namespace Exchange;
using namespace Common;

constexpr const char *kOrderHost = "127.0.0.1";
constexpr int kOrderPort = 12345;
constexpr const char *kIncGroup = "233.252.14.3";
constexpr int kIncPort = 20001;
constexpr const char *kSnapGroup = "233.252.14.1";
constexpr int kSnapPort = 20000;
constexpr int kResponseWindowMs = 2500;
constexpr int kIncrementalWindowMs = 2500;
constexpr int kSnapshotWindowMs = 70000;

auto die(const std::string &msg) -> int {
  std::cerr << "ERROR: " << msg << " errno=" << std::strerror(errno) << std::endl;
  return 1;
}

auto sendAll(int fd, const void *buf, size_t len) -> bool {
  const auto *ptr = static_cast<const uint8_t *>(buf);
  size_t sent = 0;
  while (sent < len) {
    const ssize_t n = ::send(fd, ptr + sent, len - sent, 0);
    if (n <= 0) {
      return false;
    }
    sent += static_cast<size_t>(n);
  }
  return true;
}

auto recvExactWithTimeout(int fd, void *buf, size_t len, int timeout_ms) -> bool {
  auto *ptr = static_cast<uint8_t *>(buf);
  size_t received = 0;

  while (received < len) {
    pollfd pfd{fd, POLLIN, 0};
    const int poll_rc = poll(&pfd, 1, timeout_ms);
    if (poll_rc <= 0) {
      return false;
    }
    const ssize_t n = ::recv(fd, ptr + received, len - received, 0);
    if (n <= 0) {
      return false;
    }
    received += static_cast<size_t>(n);
  }
  return true;
}

auto connectTcp() -> int {
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(kOrderPort);
  if (::inet_pton(AF_INET, kOrderHost, &addr.sin_addr) != 1) {
    return -1;
  }

  for (int i = 0; i < 80; ++i) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
      return -1;
    }

    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0) {
      return fd;
    }

    ::close(fd);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }

  return -1;
}

auto makeJoinedMcastSocket(const char *group_ip, int port) -> int {
  const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) {
    return -1;
  }

  int one = 1;
  if (::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) != 0) {
    ::close(fd);
    return -1;
  }

  sockaddr_in bind_addr{};
  bind_addr.sin_family = AF_INET;
  bind_addr.sin_port = htons(port);
  bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
  if (::bind(fd, reinterpret_cast<sockaddr *>(&bind_addr), sizeof(bind_addr)) != 0) {
    ::close(fd);
    return -1;
  }

  ip_mreq mreq{};
  mreq.imr_multiaddr.s_addr = ::inet_addr(group_ip);
  mreq.imr_interface.s_addr = htonl(INADDR_ANY);
  if (::setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) != 0) {
    ::close(fd);
    return -1;
  }

  return fd;
}

auto sendRequest(int tcp_fd, size_t seq_num, ClientId cid, OrderId oid, TickerId tid, Side side, Price px, Qty qty,
                 ClientRequestType type) -> bool {
  OMClientRequest req{};
  req.seq_num_ = seq_num;
  req.me_client_request_.type_ = type;
  req.me_client_request_.client_id_ = cid;
  req.me_client_request_.order_id_ = oid;
  req.me_client_request_.ticker_id_ = tid;
  req.me_client_request_.side_ = side;
  req.me_client_request_.price_ = px;
  req.me_client_request_.qty_ = qty;

  std::cout << "SEND " << req.toString() << std::endl;

  return sendAll(tcp_fd, &req, sizeof(req));
}

auto readAvailableResponses(int tcp_fd, int window_ms) -> std::vector<OMClientResponse> {
  std::vector<OMClientResponse> responses;
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(window_ms);

  while (std::chrono::steady_clock::now() < deadline) {
    OMClientResponse resp{};
    if (!recvExactWithTimeout(tcp_fd, &resp, sizeof(resp), 100)) {
      continue;
    }
    std::cout << "RECV " << resp.toString() << std::endl;
    responses.push_back(resp);
  }

  return responses;
}

auto readMcastUpdates(int mcast_fd, int window_ms) -> std::vector<MDPMarketUpdate> {
  std::vector<MDPMarketUpdate> updates;
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(window_ms);
  std::array<char, 64 * 1024> buf{};

  while (std::chrono::steady_clock::now() < deadline) {
    pollfd pfd{mcast_fd, POLLIN, 0};
    const int poll_rc = poll(&pfd, 1, 100);
    if (poll_rc <= 0) {
      continue;
    }

    const ssize_t n = ::recv(mcast_fd, buf.data(), buf.size(), 0);
    if (n <= 0) {
      continue;
    }

    const size_t msg_count = static_cast<size_t>(n) / sizeof(MDPMarketUpdate);
    for (size_t i = 0; i < msg_count; ++i) {
      MDPMarketUpdate update{};
      std::memcpy(&update, buf.data() + (i * sizeof(MDPMarketUpdate)), sizeof(MDPMarketUpdate));
      std::cout << "MCAST " << update.toString() << std::endl;
      updates.push_back(update);
    }
  }

  return updates;
}

auto readSnapshotCycle(int mcast_fd, int max_wait_ms) -> std::vector<MDPMarketUpdate> {
  std::vector<MDPMarketUpdate> updates;
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(max_wait_ms);
  std::array<char, 64 * 1024> buf{};

  bool started = false;
  while (std::chrono::steady_clock::now() < deadline) {
    pollfd pfd{mcast_fd, POLLIN, 0};
    const int poll_rc = poll(&pfd, 1, 250);
    if (poll_rc <= 0) {
      continue;
    }

    const ssize_t n = ::recv(mcast_fd, buf.data(), buf.size(), 0);
    if (n <= 0) {
      continue;
    }

    const size_t msg_count = static_cast<size_t>(n) / sizeof(MDPMarketUpdate);
    for (size_t i = 0; i < msg_count; ++i) {
      MDPMarketUpdate update{};
      std::memcpy(&update, buf.data() + (i * sizeof(MDPMarketUpdate)), sizeof(MDPMarketUpdate));
      std::cout << "SNAP " << update.toString() << std::endl;
      updates.push_back(update);

      if (update.me_market_update_.type_ == MarketUpdateType::SNAPSHOT_START) {
        started = true;
      }
      if (started && update.me_market_update_.type_ == MarketUpdateType::SNAPSHOT_END) {
        return updates;
      }
    }
  }

  return updates;
}

auto hasResponse(const std::vector<OMClientResponse> &responses, ClientResponseType type,
                 ClientId cid, OrderId oid) -> bool {
  for (const auto &r : responses) {
    if (r.me_client_response_.type_ == type &&
        r.me_client_response_.client_id_ == cid &&
        r.me_client_response_.client_order_id_ == oid) {
      return true;
    }
  }
  return false;
}

auto collectUpdateTypes(const std::vector<MDPMarketUpdate> &updates) -> std::set<MarketUpdateType> {
  std::set<MarketUpdateType> types;
  for (const auto &u : updates) {
    types.insert(u.me_market_update_.type_);
  }
  return types;
}

} // namespace

int main() {
  std::cout << "Starting integration client test..." << std::endl;

  const int inc_fd = makeJoinedMcastSocket(kIncGroup, kIncPort);
  if (inc_fd < 0) {
    return die("failed to join incremental multicast");
  }

  const int snap_fd = makeJoinedMcastSocket(kSnapGroup, kSnapPort);
  if (snap_fd < 0) {
    ::close(inc_fd);
    return die("failed to join snapshot multicast");
  }

  const int tcp_fd = connectTcp();
  if (tcp_fd < 0) {
    ::close(inc_fd);
    ::close(snap_fd);
    return die("failed to connect order gateway");
  }

  const ClientId cid1 = static_cast<ClientId>((::getpid() % 200) + 10);
  const ClientId cid2 = static_cast<ClientId>((cid1 + 1) % 250 + 1);
  const OrderId oid_base = static_cast<OrderId>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count() % 500000);
  const OrderId oid1 = oid_base + 1;
  const OrderId oid2 = oid_base + 2;
  const OrderId oid3 = oid_base + 3;
  const OrderId oid_missing = oid_base + 999;

  std::cout << "Using client IDs " << cid1 << " and " << cid2
            << ", order IDs base " << oid_base << std::endl;

  size_t seq_c1 = 1;
  size_t seq_c2 = 1;

  if (!sendRequest(tcp_fd, seq_c1++, cid1, oid1, 0, Side::BUY, 100, 10, ClientRequestType::NEW)) {
    return die("failed to send NEW order #1");
  }

  if (!sendRequest(tcp_fd, seq_c1++, cid1, oid1, 0, Side::BUY, 100, 0, ClientRequestType::CANCEL)) {
    return die("failed to send CANCEL order #1");
  }

  if (!sendRequest(tcp_fd, seq_c1++, cid1, oid2, 0, Side::BUY, 101, 7, ClientRequestType::NEW)) {
    return die("failed to send NEW order #2");
  }

  if (!sendRequest(tcp_fd, seq_c2++, cid2, oid3, 0, Side::SELL, 101, 4, ClientRequestType::NEW)) {
    return die("failed to send NEW order #3");
  }

  if (!sendRequest(tcp_fd, seq_c1++, cid1, oid2, 0, Side::BUY, 0, 0, ClientRequestType::CANCEL)) {
    return die("failed to send CANCEL order #2");
  }

  if (!sendRequest(tcp_fd, seq_c1++, cid1, oid_missing, 0, Side::BUY, 0, 0, ClientRequestType::CANCEL)) {
    return die("failed to send CANCEL non-existing order");
  }

  std::this_thread::sleep_for(std::chrono::milliseconds(200));

  const auto responses = readAvailableResponses(tcp_fd, kResponseWindowMs);
  const auto inc_updates = readMcastUpdates(inc_fd, kIncrementalWindowMs);
  std::cout << "Waiting for snapshot cycle (up to " << (kSnapshotWindowMs / 1000) << "s)..." << std::endl;
  const auto snap_updates = readSnapshotCycle(snap_fd, kSnapshotWindowMs);

  ::close(tcp_fd);
  ::close(inc_fd);
  ::close(snap_fd);

  bool ok = true;

  ok &= hasResponse(responses, ClientResponseType::ACCEPTED, cid1, oid1);
  ok &= hasResponse(responses, ClientResponseType::CANCELED, cid1, oid1);
  ok &= hasResponse(responses, ClientResponseType::ACCEPTED, cid1, oid2);
  ok &= hasResponse(responses, ClientResponseType::ACCEPTED, cid2, oid3);
  ok &= hasResponse(responses, ClientResponseType::FILLED, cid1, oid2);
  ok &= hasResponse(responses, ClientResponseType::FILLED, cid2, oid3);
  ok &= hasResponse(responses, ClientResponseType::CANCELED, cid1, oid2);
  ok &= hasResponse(responses, ClientResponseType::CANCEL_REJECTED, cid1, oid_missing);

  const auto inc_types = collectUpdateTypes(inc_updates);
  ok &= inc_types.count(MarketUpdateType::ADD) != 0;
  ok &= inc_types.count(MarketUpdateType::CANCEL) != 0;
  ok &= inc_types.count(MarketUpdateType::TRADE) != 0;
  ok &= inc_types.count(MarketUpdateType::MODIFY) != 0;

  bool got_snapshot_start = false;
  bool got_snapshot_end = false;
  for (const auto &u : snap_updates) {
    got_snapshot_start |= (u.me_market_update_.type_ == MarketUpdateType::SNAPSHOT_START);
    got_snapshot_end |= (u.me_market_update_.type_ == MarketUpdateType::SNAPSHOT_END);
  }
  ok &= got_snapshot_start && got_snapshot_end;

  std::cout << "Responses received: " << responses.size() << std::endl;
  std::cout << "Incremental updates received: " << inc_updates.size() << std::endl;
  std::cout << "Snapshot updates received: " << snap_updates.size() << std::endl;

  if (!ok) {
    std::cerr << "Integration test FAILED" << std::endl;
    return 2;
  }

  std::cout << "Integration test PASSED" << std::endl;
  return 0;
}
