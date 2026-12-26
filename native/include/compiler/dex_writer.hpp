#pragma once

#include <string>

#include "compiler/diagnostics.hpp"
#include "compiler/ir.hpp"
#include "compiler/options.hpp"

namespace cj2d {
namespace dex {

// Serializes an IR module into a canonical, ART-verifiable DEX file written to
// <output_dir>/classes.dex. Returns false on I/O or serialization errors.
bool writeDex(const ir::Module& module, const CompileOptions& options,
              DiagnosticEngine& diag);

// Computes the Adler-32 checksum of a byte range (matches DEX header checksum).
uint32_t adler32(const uint8_t* data, size_t len);

// Computes SHA-1 of a byte range (matches DEX header signature).
void sha1(const uint8_t* data, size_t len, uint8_t out[20]);

}  // namespace dex
}  // namespace cj2d
