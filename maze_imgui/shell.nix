{ pkgs ? import <nixpkgs> {} }:

pkgs.mkShell {
  packages = with pkgs; [
    zig
    pkg-config
    glfw
    libGL
    ffmpeg
  ];
}
