#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace cj2d {

struct SourceBuffer {
    std::string id;                 // stable path/URI used in diagnostics
    std::string text;               // UTF-8 source text
    std::vector<uint32_t> line_starts;  // byte offset of each line start

    void computeLineStarts();
};

class SourceManager {
public:
    // Returns the stable source id. Re-adding an existing id replaces its buffer
    // (used by incremental document synchronization).
    std::string addFile(const std::string& id, const std::string& text);
    std::string addFileFromDisk(const std::string& path);
    const SourceBuffer* get(const std::string& id) const;
    const std::vector<std::string>& ids() const { return order_; }

    // Convert a byte offset into 1-based (line, column).
    void lineColumn(const std::string& id, uint32_t offset,
                    uint32_t& line, uint32_t& column) const;

    // Extract a 1-based source line without its line terminator.
    bool lineText(const std::string& id, uint32_t line, std::string& out) const;

    // Extract a byte range from a source buffer.
    std::string textRange(const std::string& id, uint32_t start, uint32_t end) const;

private:
    std::unordered_map<std::string, SourceBuffer> buffers_;
    std::vector<std::string> order_;
};

}  // namespace cj2d
