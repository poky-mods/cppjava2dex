#include <nlohmann/json.hpp>

#include "compiler/compiler.hpp"
#include "compiler/diagnostics.hpp"
#include "compiler/options.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

void usage() {
    std::cerr << "cppjava2dex — native C++ Java-to-DEX compiler\n"
              << "Usage:\n"
              << "  cppjava2dex check --manifest <file> --group <name> [--android-jar <jar>] [--json]\n"
              << "  cppjava2dex check --files <file>... [--android-jar <jar>] [--json]\n"
              << "  cppjava2dex compile --manifest <file> --group <name> --output <dir>"
                 " [--android-jar <jar>] [--emit-dex]\n"
              << "  cppjava2dex dump-ast --files <file>...\n"
              << "Diagnostic options (javac-compatible):\n"
              << "  -Xlint[:categories]   enable warnings (all, none, deprecation, unchecked,\n"
              << "                        rawtypes, fallthrough; prefix a category with '-' to disable)\n"
              << "  -Xmaxerrs <n>         maximum errors to print (default 100)\n"
              << "  -Xmaxwarns <n>        maximum warnings to print (default 100)\n"
              << "  -Xdiags:<mode>        diagnostic layout (verbose, compact, legacy)\n"
              << "  -nowarn               suppress all warnings\n"
              << "  -Werror               report an error if any warnings were issued\n";
}

std::string argValue(int argc, char** argv, int& i) {
    if (i + 1 >= argc) {
        std::cerr << "missing value for " << argv[i] << "\n";
        std::exit(2);
    }
    return argv[++i];
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        usage();
        return 2;
    }
    const std::string command = argv[1];
    cj2d::CompileOptions opts;
    cj2d::DiagnosticEngine diag;
    bool json_output = false;
    bool werror = false;

    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--manifest") opts.manifest_path = argValue(argc, argv, i);
        else if (a == "--group") opts.group_name = argValue(argc, argv, i);
        else if (a == "--output") opts.output_dir = argValue(argc, argv, i);
        else if (a == "--android-jar") opts.android_jar = argValue(argc, argv, i);
        else if (a == "--release") opts.release = std::stoi(argValue(argc, argv, i));
        else if (a == "--min-api") opts.min_api = std::stoi(argValue(argc, argv, i));
        else if (a == "--emit-dex") opts.emit_dex = true;
        else if (a == "--json") json_output = true;
        else if (a == "-Xlint") diag.setLint("");
        else if (a.rfind("-Xlint:", 0) == 0) diag.setLint(a.substr(7));
        else if (a == "-Xmaxerrs") diag.setMaxErrors(static_cast<size_t>(std::stoul(argValue(argc, argv, i))));
        else if (a == "-Xmaxwarns") diag.setMaxWarnings(static_cast<size_t>(std::stoul(argValue(argc, argv, i))));
        else if (a.rfind("-Xdiags:", 0) == 0) {
            if (!diag.setDiags(a.substr(8))) {
                std::cerr << "invalid diagnostic mode: " << a.substr(8) << "\n";
                return 2;
            }
        }
        else if (a == "-nowarn") diag.setNowarn(true);
        else if (a == "-Werror") werror = true;
        else if (a == "--files") {
            while (i + 1 < argc && argv[i + 1][0] != '-') {
                opts.sources.push_back(argv[++i]);
            }
        } else if (a == "--help" || a == "-h") {
            usage();
            return 0;
        } else {
            std::cerr << "unknown option: " << a << "\n";
            usage();
            return 2;
        }
    }

    if (!opts.manifest_path.empty() && opts.group_name.empty()) {
        diag.error(opts.manifest_path, 1, 1, "CLI", "--group is required with --manifest");
        std::cerr << diag.toString();
        return 2;
    }
    if (!opts.manifest_path.empty() && !opts.group_name.empty()) {
        if (!cj2d::Compiler::loadManifestGroup(opts.manifest_path, opts.group_name, opts, diag)) {
            std::cerr << diag.toString();
            return 1;
        }
    }
    if (opts.sources.empty()) {
        std::cerr << "no source files specified\n";
        return 2;
    }

    cj2d::Compiler compiler(diag);
    auto applyWerror = [&](bool ok) {
        if (werror && diag.warningCount() > 0) {
            diag.error("", 0, 0, "WERROR", "warnings found and -Werror specified");
            return false;
        }
        return ok;
    };
    if (command == "check") {
        bool ok = applyWerror(compiler.parse(opts) && compiler.analyze(opts));
        if (json_output) {
            std::cout << diag.toJson() << "\n";
        } else {
            std::cerr << diag.toString();
            std::cout << "checked " << compiler.units().size() << " files, "
                      << compiler.symbols().classes().size() << " classes\n";
        }
        return ok ? 0 : 1;
    }
    if (command == "dump-ast") {
        bool ok = compiler.parse(opts);
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& u : compiler.units()) {
            arr.push_back({{"file", u.file}, {"package", u.package},
                           {"imports", u.imports},
                           {"types", u.root ? u.root->kind : "null"}});
        }
        std::cout << arr.dump(2) << "\n";
        return ok ? 0 : 1;
    }
    if (command == "compile") {
        bool ok = applyWerror(compiler.compile(opts));
        std::cerr << diag.toString();
        std::cout << "compiled " << compiler.units().size() << " files, "
                  << compiler.symbols().classes().size() << " classes\n";
        return ok ? 0 : 1;
    }
    usage();
    return 2;
}
