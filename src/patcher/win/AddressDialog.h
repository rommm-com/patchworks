#ifndef SMAS_PATCHER_WIN_ADDRESSDIALOG_H
#define SMAS_PATCHER_WIN_ADDRESSDIALOG_H

#include <windows.h>
#include <string>

namespace smas {
namespace patcher {

// Asks for the address of a list and shows `address` to begin with. False when the person gives up. After it `address`
// is one of listAddress, or empty when the field was.
bool askAddress(HWND owner, std::string& address);

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_WIN_ADDRESSDIALOG_H
