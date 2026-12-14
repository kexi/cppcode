{
  description = "CppCode — native C++ editor with Metal 4 acceleration";
  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";
    treefmt-nix = {
      url = "github:numtide/treefmt-nix";
      inputs.nixpkgs.follows = "nixpkgs";
    };
  };
  outputs =
    {
      self,
      nixpkgs,
      treefmt-nix,
    }:
    let
      eachSystem = nixpkgs.lib.genAttrs [
        "aarch64-darwin"
        "x86_64-darwin"
        "x86_64-linux"
        "aarch64-linux"
      ];
      project =
        system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          format = treefmt-nix.lib.evalModule pkgs ./treefmt.nix;
          native = with pkgs; [
            cmake
            ninja
            pkg-config
            qt6.wrapQtAppsHook
          ];
          libraries =
            with pkgs;
            [
              qt6.qtbase
              libvterm-neovim
            ]
            ++ lib.optionals stdenv.hostPlatform.isDarwin [
              apple-sdk_26
              (darwinMinVersionHook "14.4")
            ];
          tools =
            with pkgs;
            [
              clang-tools
              git
              ripgrep
              cmake
              ninja
            ]
            ++ lib.optionals stdenv.hostPlatform.isLinux [
              # clang-tools alone leaves single-file builds using the host's linker and runtime.
              llvmPackages.clang
              stdenv.cc
              llvmPackages.lldb
            ];
          linuxFonts = pkgs.makeFontsConf {
            fontDirectories = [
              pkgs.dejavu_fonts
              pkgs.ipaexfont
            ];
          };
          setupFonts = pkgs.lib.optionalString pkgs.stdenv.hostPlatform.isLinux ''
            export FONTCONFIG_FILE="''${FONTCONFIG_FILE:-${linuxFonts}}"
          '';
          executable =
            if pkgs.stdenv.hostPlatform.isDarwin then
              "Applications/cppcode.app/Contents/MacOS/cppcode"
            else
              "bin/cppcode";
          app = pkgs.stdenv.mkDerivation {
            pname = "cppcode";
            version = "0.1.0";
            src = pkgs.lib.fileset.toSource {
              root = ./.;
              fileset = pkgs.lib.fileset.unions [
                ./CMakeLists.txt
                ./src
                ./tests
                ./schemas
                (pkgs.lib.fileset.maybeMissing ./plugins)
                (pkgs.lib.fileset.maybeMissing ./examples)
              ];
            };
            nativeBuildInputs = native;
            buildInputs = libraries;
            nativeCheckInputs = tools ++ [ pkgs.check-jsonschema ];
            doCheck = true;
            preCheck = ''
              export QT_QPA_PLATFORM=offscreen
              export CPPCODE_PACKAGE_TEST=1
              export HOME="$TMPDIR"
              ${setupFonts}
            '';
            # The recursive hook also visits plugin executables and can crash in isMachO.
            dontWrapQtApps = true;
            preFixup = ''
              wrapQtApp "$out/${executable}" --prefix PATH : ${pkgs.lib.makeBinPath tools} ${pkgs.lib.optionalString pkgs.stdenv.hostPlatform.isLinux "--set-default FONTCONFIG_FILE ${linuxFonts}"}
            '';
          };
        in
        {
          packages.default = app;
          apps.default = {
            type = "app";
            program = "${app}/${executable}";
            meta.description = "CppCode desktop editor";
          };
          devShells.default = pkgs.mkShell {
            nativeBuildInputs =
              native
              ++ tools
              ++ (with pkgs; [
                just
                lefthook
                actionlint
                gitleaks
                check-jsonschema
                pinact
                nixfmt
                shfmt
                shellcheck
              ]);
            buildInputs = libraries;
            shellHook = ''
              ${setupFonts}
              export QT_PLUGIN_PATH="${pkgs.qt6.qtbase}/${pkgs.qt6.qtbase.qtPluginPrefix}''${QT_PLUGIN_PATH:+:}$QT_PLUGIN_PATH"
            '';
          };
          formatter = format.config.build.wrapper;
          checks = {
            formatting = format.config.build.check self;
            inherit app;
          };
        };
      all = eachSystem project;
    in
    {
      packages = eachSystem (system: all.${system}.packages);
      apps = eachSystem (system: all.${system}.apps);
      devShells = eachSystem (system: all.${system}.devShells);
      formatter = eachSystem (system: all.${system}.formatter);
      checks = eachSystem (system: all.${system}.checks);
    };
}
