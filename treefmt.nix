{ pkgs, ... }:
{
  projectRootFile = "flake.nix";
  programs = {
    nixfmt.enable = true;
    clang-format.enable = true;
    shfmt = {
      enable = true;
      indent_size = 4;
    };
  };
  settings = {
    global.excludes = [
      "build*/**"
      ".direnv/**"
      "flake.lock"
    ];
    formatter = {
      clang-format = {
        includes = [
          "*.cpp"
          "*.hpp"
          "*.mm"
          "*.h"
        ];
        command = pkgs.lib.mkForce "${pkgs.clang-tools}/bin/clang-format";
      };
      just = {
        command = "${pkgs.just}/bin/just";
        options = [
          "--unstable"
          "--fmt"
          "--justfile"
        ];
        includes = [ "justfile" ];
      };
    };
  };
}
