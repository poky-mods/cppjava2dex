#include "compiler/source_manager.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace cj2d {

void SourceBuffer::computeLineStarts() {
    line_starts.clear();
    line_starts.push_back(0);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n') {
            line_starts.push_back(static_cast<uint32_t>(i + 1));
        }
    }
}

std::string SourceManager::addFile(const std::string& id, const std::string& text) {
    if (buffers_.find(id) == buffers_.end()) {
        order_.push_back(id);
    }
    SourceBuffer buf;
    buf.id = id;
    buf.text = text;
    buf.computeLineStarts();
    buffers_[id] = std::move(buf);
    return id;
}

std::string SourceManager::addFileFromDisk(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return addFile(path, "");
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return addFile(path, ss.str());
}

const SourceBuffer* SourceManager::get(const std::string& id) const {
    auto it = buffers_.find(id);
    return it == buffers_.end() ? nullptr : &it->second;
}

void SourceManager::lineColumn(const std::string& id, uint32_t offset,
                               uint32_t& line, uint32_t& column) const {
    const SourceBuffer* buf = get(id);
    if (!buf || buf->line_starts.empty()) {
        line = 1;
        column = 1;
        return;
    }
    auto it = std::upper_bound(buf->line_starts.begin(), buf->line_starts.end(), offset);
    size_t idx = static_cast<size_t>(it - buf->line_starts.begin()) - 1;
    line = static_cast<uint32_t>(idx + 1);
    column = offset - buf->line_starts[idx] + 1;
}

bool SourceManager::lineText(const std::string& id, uint32_t line, std::string& out) const {
    const SourceBuffer* buf = get(id);
    if (!buf || line == 0 || line > buf->line_starts.size()) return false;
    uint32_t start = buf->line_starts[line - 1];
    uint32_t end = line < buf->line_starts.size() ? buf->line_starts[line] - 1
                                                  : static_cast<uint32_t>(buf->text.size());
    // Strip a trailing CR from CRLF line endings.
    if (end > start && buf->text[end - 1] == '\r') --end;
    out = buf->text.substr(start, end - start);
    return true;
}

std::string SourceManager::textRange(const std::string& id, uint32_t start, uint32_t end) const {
    const SourceBuffer* buf = get(id);
    if (!buf || start > end || end > buf->text.size()) return "";
    return buf->text.substr(start, end - start);
}

}  // namespace cj2d
