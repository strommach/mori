const std = @import("std");

const c_flags: []const []const u8 = &.{
    "-std=c11",
    "-Wall",
    "-Wextra",
    "-Wpedantic",
    "-Werror",
    "-Wshadow",
    "-Wconversion",
    "-Wno-sign-conversion",
    "-D_POSIX_C_SOURCE=200809L",
    "-D_DARWIN_C_SOURCE",
    "-D_DEFAULT_SOURCE",
};

const vendor_c_flags: []const []const u8 = &.{
    "-std=c11",
    "-Wno-everything",
};

const pcre2_c_flags: []const []const u8 = &.{
    "-std=c11",
    "-Wno-everything",
    "-DHAVE_CONFIG_H",
    "-DPCRE2_CODE_UNIT_WIDTH=8",
    "-DSUPPORT_PCRE2_8=1",
    "-DSUPPORT_UNICODE=1",
    "-DPCRE2_STATIC=1",
    "-DHAVE_STDINT_H=1",
    "-DHAVE_INTTYPES_H=1",
    "-DHAVE_LIMITS_H=1",
    "-DHAVE_STDLIB_H=1",
    "-DHAVE_STRING_H=1",
    "-DHAVE_UNISTD_H=1",
    "-DHAVE_ASSERT_H=1",
};

const pcre2_sources: []const []const u8 = &.{
    "pcre2_auto_possess.c",
    "pcre2_chartables.c",
    "pcre2_chkdint.c",
    "pcre2_compile.c",
    "pcre2_compile_cgroup.c",
    "pcre2_compile_class.c",
    "pcre2_config.c",
    "pcre2_context.c",
    "pcre2_convert.c",
    "pcre2_dfa_match.c",
    "pcre2_error.c",
    "pcre2_extuni.c",
    "pcre2_find_bracket.c",
    "pcre2_maketables.c",
    "pcre2_match.c",
    "pcre2_match_data.c",
    "pcre2_match_next.c",
    "pcre2_newline.c",
    "pcre2_ord2utf.c",
    "pcre2_pattern_info.c",
    "pcre2_script_run.c",
    "pcre2_serialize.c",
    "pcre2_string_utils.c",
    "pcre2_study.c",
    "pcre2_substitute.c",
    "pcre2_substring.c",
    "pcre2_tables.c",
    "pcre2_ucd.c",
    "pcre2_valid_utf.c",
    "pcre2_xclass.c",
};

const core_sources: []const []const u8 = &.{
    "base.c",
    "buf.c",
    "regex.c",
    "sel.c",
    "tty.c",
    "render.c",
    "keymap.c",
    "picker.c",
    "layout.c",
    "pipe.c",
    "clipboard.c",
    "ipc.c",
    "syntax.c",
    "config.c",
    "editor.c",
};

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    // -------------------------------------------------------------------------
    // Vendored static C libraries (compiled once & cached by Zig)
    // -------------------------------------------------------------------------
    const vendor_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    vendor_mod.addIncludePath(b.path("vendor/utf8proc"));
    vendor_mod.addIncludePath(b.path("vendor/tomlc17"));
    vendor_mod.addIncludePath(b.path("vendor/stb"));
    vendor_mod.addIncludePath(b.path("vendor/pcre2"));

    vendor_mod.addCSourceFiles(.{
        .root = b.path("vendor/utf8proc"),
        .files = &.{"utf8proc.c"},
        .flags = &.{ "-std=c11", "-Wno-everything", "-DUTF8PROC_STATIC" },
    });
    vendor_mod.addCSourceFiles(.{
        .root = b.path("vendor/tomlc17"),
        .files = &.{"tomlc17.c"},
        .flags = vendor_c_flags,
    });
    vendor_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{"vendor_impl.c"},
        .flags = vendor_c_flags,
    });
    vendor_mod.addCSourceFiles(.{
        .root = b.path("vendor/pcre2"),
        .files = pcre2_sources,
        .flags = pcre2_c_flags,
    });

    const vendor_lib = b.addLibrary(.{
        .name = "mori_vendor",
        .linkage = .static,
        .root_module = vendor_mod,
    });

    // -------------------------------------------------------------------------
    // Helper to configure common include paths, defines, and core sources
    // -------------------------------------------------------------------------
    const configureModule = struct {
        fn apply(builder: *std.Build, mod: *std.Build.Module, vlib: *std.Build.Step.Compile) void {
            mod.addIncludePath(builder.path("src"));
            mod.addIncludePath(builder.path("vendor/utf8proc"));
            mod.addIncludePath(builder.path("vendor/tomlc17"));
            mod.addIncludePath(builder.path("vendor/stb"));
            mod.addIncludePath(builder.path("vendor/pcre2"));
            mod.addCMacro("UTF8PROC_STATIC", "1");
            mod.addCMacro("PCRE2_CODE_UNIT_WIDTH", "8");
            mod.addCMacro("PCRE2_STATIC", "1");
            mod.linkLibrary(vlib);
            if (core_sources.len > 0) {
                mod.addCSourceFiles(.{
                    .root = builder.path("src"),
                    .files = core_sources,
                    .flags = c_flags,
                });
            }
        }
    }.apply;

    // -------------------------------------------------------------------------
    // `mori` editor executable
    // -------------------------------------------------------------------------
    const mori_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    configureModule(b, mori_mod, vendor_lib);
    mori_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{"main.c"},
        .flags = c_flags,
    });

    const mori_exe = b.addExecutable(.{
        .name = "mori",
        .root_module = mori_mod,
    });
    b.installArtifact(mori_exe);

    const run_cmd = b.addRunArtifact(mori_exe);
    run_cmd.step.dependOn(b.getInstallStep());
    run_cmd.addPassthruArgs();
    const run_step = b.step("run", "Run mori");
    run_step.dependOn(&run_cmd.step);

    // -------------------------------------------------------------------------
    // `mori-ctl` CLI executable
    // -------------------------------------------------------------------------
    const ctl_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    ctl_mod.addIncludePath(b.path("src"));
    ctl_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{"ctl_main.c"},
        .flags = c_flags,
    });

    const ctl_exe = b.addExecutable(.{
        .name = "mori-ctl",
        .root_module = ctl_mod,
    });
    b.installArtifact(ctl_exe);

    // -------------------------------------------------------------------------
    // Unit test suite (`zig build test`)
    // -------------------------------------------------------------------------
    const test_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    configureModule(b, test_mod, vendor_lib);
    test_mod.addIncludePath(b.path("tests"));
    test_mod.addCSourceFiles(.{
        .root = b.path("tests"),
        .files = &.{
            "test_main.c",
            "test_base.c",
            "test_buf.c",
            "test_sel.c",
            "test_tty.c",
            "test_render.c",
            "test_keymap.c",
            "test_picker.c",
            "test_layout.c",
            "test_pipe.c",
            "test_clipboard.c",
            "test_ipc.c",
            "test_syntax.c",
            "test_config.c",
            "test_editor.c",
            "test_stress.c",
        },
        .flags = c_flags,
    });

    const test_exe = b.addExecutable(.{
        .name = "mori_tests",
        .root_module = test_mod,
    });
    const run_tests = b.addRunArtifact(test_exe);
    const test_step = b.step("test", "Run unit tests");
    test_step.dependOn(&run_tests.step);

    // -------------------------------------------------------------------------
    // Benchmarks (`zig build bench -Doptimize=ReleaseFast`)
    // -------------------------------------------------------------------------
    const bench_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    configureModule(b, bench_mod, vendor_lib);
    bench_mod.addCSourceFiles(.{
        .root = b.path("tests"),
        .files = &.{"bench.c"},
        .flags = c_flags,
    });

    const bench_exe = b.addExecutable(.{
        .name = "mori_bench",
        .root_module = bench_mod,
    });
    const run_bench = b.addRunArtifact(bench_exe);
    const bench_step = b.step("bench", "Run performance benchmarks");
    bench_step.dependOn(&run_bench.step);
}
