const std = @import("std");

// mirror changes here with bindings.js
fn outputPath(target: std.Build.ResolvedTarget) []const u8 {
    const os = target.result.os.tag;
    const arch = target.result.cpu.arch;
    const abi = target.result.abi;

    switch (os) {
        .macos => switch (arch) {
            .aarch64 => return "../npm/darwin-arm64/canvas.node",
            .x86_64 => return "../npm/darwin-x64/canvas.node",
            else => {},
        },
        .linux => switch (arch) {
            .arm => switch (abi) {
                .gnueabihf => return "../npm/linux-arm-gnueabihf/canvas.node",
                else => {},
            },
            .x86 => switch (abi) {
                .gnu => return "../npm/linux-x86-gnu/canvas.node",
                .musl => return "../npm/linux-x86-musl/canvas.node",
                else => {},
            },
            .aarch64 => switch (abi) {
                .gnu => return "../npm/linux-arm64-gnu/canvas.node",
                .musl => return "../npm/linux-arm64-musl/canvas.node",
                else => {},
            },
            .riscv64 => switch (abi) {
                .gnu => return "../npm/linux-riscv64-gnu/canvas.node",
                else => {},
            },
            .x86_64 => switch (abi) {
                .gnu => return "../npm/linux-x64-gnu/canvas.node",
                .musl => return "../npm/linux-x64-musl/canvas.node",
                else => {},
            },
            else => {},
        },
        .windows => switch (arch) {
            .aarch64 => return "../npm/win32-arm64/canvas.node",
            .x86_64 => return "../npm/win32-x64/canvas.node",
            .x86 => return "../npm/win32-x86/canvas.node",
            else => {},
        },
        else => {},
    }

    return "../bin/canvas.node";
}

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const asan = b.option(bool, "asan", "Build with ASAN") orelse false;

    const cairo = b.dependency("cairo", .{
        .target = target,
        .optimize = optimize,
    }).artifact("cairo");

    const libjpeg_turbo = b.dependency("libjpeg_turbo", .{
        .target = target,
        .optimize = optimize,
        .pie = true,
    }).artifact("libjpeg_turbo");

    const giflib = b.dependency("giflib", .{
        .target = target,
        .optimize = optimize,
    }).artifact("giflib");

    const libpng = b.dependency("libpng", .{
        .target = target,
        .optimize = optimize,
    }).artifact("png");

    const sheenbidi = b.dependency("sheenbidi", .{
        .target = target,
        .optimize = optimize,
    }).artifact("sheenbidi");

    const zg = b.dependency("zg", .{
        .target = target,
        .optimize = optimize,
    });

    const harfbuzz = b.dependency("harfbuzz", .{
        .target = target,
        .optimize = optimize,
    }).artifact("harfbuzz");

    const lunasvg = b.dependency("lunasvg", .{
        .target = target,
        .optimize = optimize,
    }).artifact("lunasvg");

    const unicode = b.addLibrary(.{
        .name = "unicode",
        .linkage = .static,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .root_source_file = b.path("src/unicode.zig"),
            .link_libc = true,
            .pic = true,
        }),
    });

    unicode.root_module.addImport("Scripts", zg.module("Scripts"));
    unicode.root_module.addImport("Graphemes", zg.module("Graphemes"));

    const canvas = b.addLibrary(.{
        .name = "canvas",
        .linkage = .dynamic,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .pic = true,
            .link_libc = true,
            .link_libcpp = true,
        }),
    });

    const node_api = b.dependency("node_api", .{
        .target = target,
        .optimize = optimize,
    }).artifact("node_api");

    canvas.root_module.addCSourceFiles(.{
        .files = &.{
            "src/bmp/BMPParser.cc",
            "src/Canvas.cc",
            "src/CanvasGradient.cc",
            "src/CanvasPattern.cc",
            "src/CanvasRenderingContext2d.cc",
            "src/closure.cc",
            "src/color.cc",
            "src/CSSTokenizer.cc",
            "src/Image.cc",
            "src/ImageData.cc",
            "src/init.cc",
            "src/itemize.cc",
            "src/FontManager.cc",
            switch (target.result.os.tag) {
                .windows => "src/FontManagerWindows.cc",
                .macos => "src/FontManagerMacos.cc",
                else => "src/FontManagerLinux.cc",
            },
            "src/FontFace.cc",
            "src/FontFaceSet.cc",
            "src/FontParser.cc",
            "src/FontLayout.cc",
        },
        .flags = &.{
            "-DNAPI_DISABLE_CPP_EXCEPTIONS",
            "-DNODE_ADDON_API_ENABLE_MAYBE",
            "-D_USE_MATH_DEFINES",
            "-std=c++20",
            // dlclose gets called on the addon
            // https://maskray.me/blog/2024-03-17-c++-exit-time-destructors
            "-fno-c++-static-destructors",
            if (target.result.os.tag == .windows) "-DCAIRO_WIN32_STATIC_BUILD" else "",
            if (asan) "-fsanitize=address" else "",
            "-DLUNASVG_BUILD_STATIC",
            "-Werror=unreachable-code-aggressive",
            "-Werror",
        },
    });

    canvas.linker_allow_shlib_undefined = true;

    if (optimize != .Debug) {
        canvas.root_module.strip = true;
    }

    canvas.root_module.addObjectFile(node_api.getEmittedBin());
    canvas.root_module.addSystemIncludePath(node_api.getEmittedIncludeTree());
    canvas.root_module.linkLibrary(cairo);
    canvas.root_module.linkLibrary(libjpeg_turbo);
    canvas.root_module.linkLibrary(libpng);
    canvas.root_module.linkLibrary(giflib);
    canvas.root_module.linkLibrary(sheenbidi);
    canvas.root_module.linkLibrary(unicode);
    canvas.root_module.linkLibrary(harfbuzz);
    canvas.root_module.linkLibrary(lunasvg);

    // some deps, especially lunasvg, compile with -ffunction-sections and
    // -fdata-sections so we don't have to distribute unused parts of libraries
    canvas.link_gc_sections = true;

    if (target.result.os.tag == .windows) {
        canvas.root_module.linkSystemLibrary("dwrite", .{});
    }

    if (target.result.os.tag == .macos) {
        // The SDK the toolchain is pointed at, whether that is a full Xcode
        // or just the Command Line Tools. The macOS version a binary runs on
        // comes from the target, not from this.
        const sdk_path = std.mem.trim(
            u8,
            b.run(&.{ "xcrun", "--show-sdk-path" }),
            " \r\n",
        );

        canvas.root_module.addSystemFrameworkPath(.{
            .cwd_relative = b.pathJoin(&.{ sdk_path, "System/Library/Frameworks" }),
        });
        canvas.root_module.addSystemIncludePath(.{
            .cwd_relative = b.pathJoin(&.{ sdk_path, "usr/include" }),
        });
        canvas.root_module.addLibraryPath(.{
            .cwd_relative = b.pathJoin(&.{ sdk_path, "usr/lib" }),
        });

        // FontManagerMacos.cc uses these. linker_allow_shlib_undefined would
        // otherwise leave them to whatever the host process happens to have
        // loaded: Node.js has them, Bun does not.
        canvas.root_module.linkFramework("CoreText", .{});
        canvas.root_module.linkFramework("CoreFoundation", .{});
    }

    const move = b.addInstallFile(canvas.getEmittedBin(), outputPath(target));
    move.step.dependOn(&canvas.step);
    b.getInstallStep().dependOn(&move.step);
}
