// Builds the Luau compiler (ref/luau Compiler + Bytecode + Ast + Common) into the app with the `cc` crate and a small
// C shim. The sources are the SAME commit as the device VM (firmware/components/jx_luau), so the bytecode matches.
// Only what luau_compile needs is built: no VM, no Analysis, no CodeGen.
use std::path::{Path, PathBuf};

const FILES: &[&str] = &[
    "Common/src/BytecodeWire.cpp",
    "Common/src/StringUtils.cpp",
    "Common/src/TimeTrace.cpp",
    "Ast/src/Allocator.cpp",
    "Ast/src/Ast.cpp",
    "Ast/src/Confusables.cpp",
    "Ast/src/Cst.cpp",
    "Ast/src/Lexer.cpp",
    "Ast/src/Location.cpp",
    "Ast/src/Parser.cpp",
    "Ast/src/PrettyPrinter.cpp",
    "Bytecode/src/BytecodeBuilder.cpp",
    "Bytecode/src/BytecodeDump.cpp",
    "Bytecode/src/BytecodeGraph.cpp",
    "Bytecode/src/Sccp.cpp",
    "Compiler/src/Compiler.cpp",
    "Compiler/src/Builtins.cpp",
    "Compiler/src/BuiltinFolding.cpp",
    "Compiler/src/ConstantFolding.cpp",
    "Compiler/src/CostModel.cpp",
    "Compiler/src/TableShape.cpp",
    "Compiler/src/Types.cpp",
    "Compiler/src/ValueTracking.cpp",
    "Compiler/src/lcode.cpp",
];

fn main() {
    // relative path from pc/src-tauri to the Luau checkout
    let luau: PathBuf = Path::new("../../ref/luau").to_path_buf();
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-changed=luau/janus_luau.cpp");

    let mut b = cc::Build::new();
    b.cpp(true).std("c++17").warnings(false);
    // The Luau compiler reports errors by throwing C++ exceptions: they must stay on (MSVC: /EHsc; gcc: default).
    b.flag_if_supported("/EHsc");
    b.opt_level(2);
    for d in ["Common/include", "Ast/include", "Bytecode/include", "Compiler/include", "Compiler/src", "Bytecode/src"] {
        b.include(luau.join(d));
    }
    for f in FILES {
        let p = luau.join(f);
        println!("cargo:rerun-if-changed={}", p.display());
        b.file(p);
    }
    b.file("luau/janus_luau.cpp");
    b.compile("janus_luau");
    tauri_build::build()
}
