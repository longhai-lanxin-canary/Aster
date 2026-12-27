#pragma once

#include <aster/sync/interface_policy.hpp>

#include <string>
#include <vector>

namespace aster::sync::lan {

/// 平台接口枚举（POSIX `getifaddrs` / Windows `GetAdaptersAddresses`）。
/// 只读取系统接口表，不创建任何 socket。失败时返回空并向 *error 写入原因。
std::vector<InterfaceRecord> enumerate_interfaces(std::string* error);

} // namespace aster::sync::lan
