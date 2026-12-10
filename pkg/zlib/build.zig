const std = @import("std");

pub fn build(b: *std.Build) void {
    const upstream = b.dependency("zlib", .{});
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const lib = b.addLibrary(.{
        .name = "z",
        .linkage = .static,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
            .pic = true,
        }),
    });

    const zlib_h = b.addConfigHeader(.{
        .style = .{ .cmake = upstream.path("zlib.h.in") },
        .include_path = "zlib.h",
    }, .{ .ZLIB_SYMBOL_PREFIX = "" });
    const gzread_mangle = b.addConfigHeader(.{
        .style = .{ .cmake = upstream.path("gzread_mangle.h.in") },
        .include_path = "gzread_mangle.h",
    }, .{ .ZLIB_SYMBOL_PREFIX = "" });
    const headers = b.addWriteFiles();
    const zconf = headers.addCopyFile(upstream.path("zconf.h.in"), "zconf.h");
    const mangling = headers.addCopyFile(upstream.path("zlib_name_mangling.h.empty"), "zlib_name_mangling.h");

    lib.root_module.addConfigHeader(zlib_h);
    lib.root_module.addConfigHeader(gzread_mangle);
    lib.root_module.addIncludePath(headers.getDirectory());
    lib.root_module.addIncludePath(upstream.path(""));
    lib.root_module.addCMacro("ZLIB_COMPAT", "1");
    lib.root_module.addCMacro("WITH_GZFILEOP", "1");
    lib.root_module.addCMacro("WITH_ALL_FALLBACKS", "1");
    lib.root_module.addCMacro("WITHOUT_CHORBA", "1");
    lib.root_module.addCMacro("WITHOUT_CHORBA_SSE", "1");
    lib.root_module.addCMacro("HAVE_ATTRIBUTE_ALIGNED", "1");
    lib.root_module.addCMacro("HAVE_BUILTIN_CTZ", "1");
    lib.root_module.addCMacro("HAVE_BUILTIN_CTZLL", "1");
    lib.root_module.addCMacro("HAVE_BUILTIN_ASSUME_ALIGNED", "1");
    if (target.result.os.tag != .windows)
        lib.root_module.addCMacro("HAVE_UNISTD_H", "1");

    lib.root_module.addCSourceFiles(.{
        .root = upstream.path(""),
        .files = &.{
            "adler32.c",
            "compress.c",
            "cpu_features.c",
            "crc32.c",
            "crc32_braid_comb.c",
            "deflate.c",
            "deflate_fast.c",
            "deflate_huff.c",
            "deflate_medium.c",
            "deflate_quick.c",
            "deflate_rle.c",
            "deflate_slow.c",
            "deflate_stored.c",
            "functable.c",
            "infback.c",
            "inflate.c",
            "inftrees.c",
            "insert_string.c",
            "insert_string_roll.c",
            "trees.c",
            "uncompr.c",
            "zutil.c",
            "gzlib.c",
            "gzread.c",
            "gzwrite.c",
            "arch/generic/adler32_c.c",
            "arch/generic/adler32_fold_c.c",
            "arch/generic/chunkset_c.c",
            "arch/generic/compare256_c.c",
            "arch/generic/crc32_braid_c.c",
            "arch/generic/crc32_fold_c.c",
            "arch/generic/slide_hash_c.c",
        },
    });

    if (target.result.cpu.arch == .x86_64 or target.result.cpu.arch == .x86) {
        lib.root_module.addCMacro("WITH_OPTIM", "1");
        lib.root_module.addCMacro("X86_FEATURES", "1");
        lib.root_module.addCMacro("HAVE_CPUID_GNU", "1");
        lib.root_module.addCMacro("X86_SSE2", "1");
        lib.root_module.addCMacro("X86_SSSE3", "1");
        lib.root_module.addCMacro("X86_SSE42", "1");
        lib.root_module.addCMacro("X86_PCLMULQDQ_CRC", "1");
        lib.root_module.addCMacro("X86_AVX2", "1");
        lib.root_module.addCSourceFiles(.{
            .root = upstream.path(""),
            .files = &.{"arch/x86/x86_features.c"},
        });
        const x86_sets = .{
            .{ "sse2", &.{.sse2}, &.{ "arch/x86/chunkset_sse2.c", "arch/x86/compare256_sse2.c", "arch/x86/slide_hash_sse2.c" } },
            .{ "ssse3", &.{.ssse3}, &.{ "arch/x86/adler32_ssse3.c", "arch/x86/chunkset_ssse3.c" } },
            .{ "sse42", &.{.sse4_2}, &.{"arch/x86/adler32_sse42.c"} },
            .{ "pclmul", &.{ .sse4_2, .pclmul }, &.{"arch/x86/crc32_pclmulqdq.c"} },
            .{ "avx2", &.{ .avx2, .bmi2 }, &.{ "arch/x86/adler32_avx2.c", "arch/x86/chunkset_avx2.c", "arch/x86/compare256_avx2.c", "arch/x86/slide_hash_avx2.c" } },
        };
        inline for (x86_sets) |set| {
            var query = target.query;
            inline for (set[1]) |feature| {
                const index = @intFromEnum(@as(std.Target.x86.Feature, feature));
                query.cpu_features_add.addFeature(index);
                query.cpu_features_sub.removeFeature(index);
            }
            inline for (set[2], 0..) |source, i| {
                const simd = b.addObject(.{
                    .name = b.fmt("z_{s}_{d}", .{ set[0], i }),
                    .root_module = b.createModule(.{
                        .target = b.resolveTargetQuery(query),
                        .optimize = optimize,
                        .link_libc = true,
                        .pic = true,
                    }),
                });
                simd.root_module.addConfigHeader(zlib_h);
                simd.root_module.addIncludePath(headers.getDirectory());
                simd.root_module.addIncludePath(upstream.path(""));
                simd.root_module.addCMacro("ZLIB_COMPAT", "1");
                simd.root_module.addCMacro("WITH_GZFILEOP", "1");
                simd.root_module.addCMacro("HAVE_ATTRIBUTE_ALIGNED", "1");
                simd.root_module.addCMacro("HAVE_BUILTIN_CTZ", "1");
                simd.root_module.addCMacro("HAVE_BUILTIN_CTZLL", "1");
                simd.root_module.addCMacro("HAVE_BUILTIN_ASSUME_ALIGNED", "1");
                simd.root_module.addCMacro("X86_SSE2", "1");
                simd.root_module.addCMacro("X86_SSSE3", "1");
                simd.root_module.addCMacro("X86_SSE42", "1");
                simd.root_module.addCMacro("X86_PCLMULQDQ_CRC", "1");
                simd.root_module.addCMacro("X86_AVX2", "1");
                simd.root_module.addCSourceFile(.{
                    .file = upstream.path(source),
                });
                lib.root_module.addObject(simd);
            }
        }
    } else if (target.result.cpu.arch == .aarch64) {
        lib.root_module.addCMacro("WITH_OPTIM", "1");
        lib.root_module.addCMacro("ARM_FEATURES", "1");
        lib.root_module.addCMacro("ARM_NEON", "1");
        lib.root_module.addCMacro("ARM_NEON_HASLD4", "1");
        lib.root_module.addCSourceFiles(.{
            .root = upstream.path(""),
            .files = &.{
                "arch/arm/arm_features.c",
                "arch/arm/adler32_neon.c",
                "arch/arm/chunkset_neon.c",
                "arch/arm/compare256_neon.c",
                "arch/arm/slide_hash_neon.c",
            },
        });
    }

    lib.installConfigHeader(zlib_h);
    lib.installHeader(zconf, "zconf.h");
    lib.installHeader(mangling, "zlib_name_mangling.h");
    b.installArtifact(lib);
}
