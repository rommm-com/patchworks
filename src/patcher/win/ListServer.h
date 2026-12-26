#ifndef SMAS_PATCHER_WIN_LISTSERVER_H
#define SMAS_PATCHER_WIN_LISTSERVER_H

#include <cstdint>
#include <string>
#include <vector>

namespace smas {
namespace patcher {

// Fetches files over the network, one after the other. It keeps nothing: no cache, and cookies only while it lives.
class ListServer {
public:
    ListServer();
    ~ListServer();
    ListServer(const ListServer&) = delete;
    ListServer& operator=(const ListServer&) = delete;

    // Waits for the answer, so never on the thread of the window. The result means what it does for patcher::Fetch.
    int get(const std::string& address, uint64_t most, std::vector<uint8_t>& bytes);

private:
    void* session_ = nullptr;
};

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_WIN_LISTSERVER_H
