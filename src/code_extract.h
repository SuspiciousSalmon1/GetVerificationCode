#pragma once

#include <optional>
#include <string>

std::optional<std::string> extract_code(const std::string& subject, const std::string& body);
