const std = @import("std");

const imgui = "external/imgui/";

const app_sources = [_][]const u8{
    "src/main.cpp",
    "src/maze.cpp",
    "src/renderer.cpp",
};

const imgui_sources = [_][]const u8{
    imgui ++ "imgui.cpp",
    imgui ++ "imgui_draw.cpp",
    imgui ++ "imgui_tables.cpp",
    imgui ++ "imgui_widgets.cpp",
    imgui ++ "backends/imgui_impl_glfw.cpp",
    imgui ++ "backends/imgui_impl_opengl3.cpp",
};

const include_dirs = [_][]const u8{
    "src",
    imgui,
    imgui ++ "backends",
};

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });

    const cdb_dir = b.pathFromRoot(".zig-cache/cdb");
    mod.addCSourceFiles(.{
        .files = &app_sources,
        .flags = &.{ "-std=c++23", "-Wall", "-Wextra", "-gen-cdb-fragment-path", cdb_dir },
    });
    mod.addCSourceFiles(.{
        .files = &imgui_sources,
        .flags = &.{ "-std=c++23", "-gen-cdb-fragment-path", cdb_dir },
    });

    for (include_dirs) |dir| mod.addIncludePath(b.path(dir));

    mod.linkSystemLibrary("glfw", .{});
    mod.linkSystemLibrary("GL", .{});

    const exe = b.addExecutable(.{
        .name = "maze_imgui",
        .root_module = mod,
    });
    b.installArtifact(exe);

    const copy = b.addUpdateSourceFiles();
    copy.addCopyFileToSource(exe.getEmittedBin(), "build-zig/maze_imgui");
    b.getInstallStep().dependOn(&copy.step);

    const run = b.addRunArtifact(exe);
    if (b.args) |args| run.addArgs(args);
    run.step.dependOn(&copy.step);
    b.step("run", "Run the native Linux Maze ImGui app").dependOn(&run.step);

    const test_run = b.addRunArtifact(exe);
    test_run.addArg("--test");
    test_run.step.dependOn(&copy.step);
    b.step("test", "Run headless C++ maze generation & rendering tests").dependOn(&test_run.step);

    const merge =
        \\cat .zig-cache/cdb/*.json |
        \\sed -e 's/"-Xclang", "-target-feature", "-Xclang", "[^"]*", //g' -e "s|$(pwd)/|./|g" |
        \\awk 'match($0, /"file": "[^"]+"/) { file = substr($0, RSTART + 9, RLENGTH - 10); if (seen[file]++) next; sub(/,$/, ""); entries[++count] = $0 } END { print "["; for (i = 1; i <= count; i++) printf "%s%s\n", entries[i], (i < count ? "," : ""); print "]" }' > compile_commands.json
    ;
    const cdb = b.addSystemCommand(&.{ "sh", "-c", merge });
    cdb.setCwd(b.path("."));
    cdb.step.dependOn(&copy.step);
    b.step("cdb", "Write compile_commands.json for clangd").dependOn(&cdb.step);
}
