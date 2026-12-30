{
  description = "The dev flake for ham, an audio decoder and playback library";

  inputs = {
    nixpkgs.url = "github:nixos/nixpkgs?ref=nixos-unstable";
    htils.url = "github:h4rldev/htils";
    cheese.url = "git+https://codeberg.org/h4rl/cheese";
    bread.url = "git+https://codeberg.org/h4rl/bread";
    butter.url = "git+https://codeberg.org/h4rl/butter";
    mozzarella.url = "git+https://codeberg.org/h4rl/mozzarella";
    conjure.url = "git+https://codeberg.org/h4rl/conjure";
  };

  outputs = {
    self, nixpkgs, htils, cheese, bread, butter, mozzarella, conjure
  }: let
    systems = ["x86_64-linux" "aarch64-linux" "aarch64-darwin"];
    forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f (import nixpkgs {inherit system;}));
  in {
     packages = forAllSystems (pkgs: let
      system = pkgs.stdenv.hostPlatform.system;
      libExt =
        if pkgs.stdenv.hostPlatform.isDarwin
        then "dylib"
        else "so";

      mkHam = {
        name,
        profile,
      }: let
        artifact = "lib/${profile}/libham.${libExt}";
      in
        pkgs.stdenv.mkDerivation {
          pname = name;
          version = "0.1.0";

          src = ./.;

          nativeBuildInputs = [
            conjure.packages.${system}.default
            pkgs.gcc
            pkgs.mold
            pkgs.pkg-config
          ];

          buildInputs = [
            htils.packages.${system}.htils-threadsafe
            pkgs.ffmpeg-headless
            pkgs.pipewire
          ];

          buildPhase = ''
            runHook preBuild
            conjure as ${profile} build --no-progress
            runHook postBuild
          '';

          doCheck = true;
          checkPhase = ''
            runHook preCheck
            conjure as debug test --no-progress
            runHook postCheck
          '';

          installPhase = ''
            runHook preInstall
            mkdir -p $out/lib/pkgconfig
            mkdir -p $out/include/ham

            cp ${artifact} $out/lib
            sed -e "s|^prefix=.*|prefix=$out|" \
              -e "s|^libdir=.*|libdir=$out/lib|" \
              lib/${profile}/pkgconfig/ham.pc \
              > $out/lib/pkgconfig/ham.pc

            cp include/ham.h $out/include
            cp include/ham/*.h $out/include/ham

            runHook postInstall
          '';
        };
    in {
      ham = mkHam {
        name = "ham";
        profile = "release";
      };

      ham-debug = mkHam {
        name = "ham-debug";
        profile = "debug";
      };
    });

    devShells = forAllSystems (pkgs: {
      default = pkgs.mkShell {
        name = "ham-dev";

        buildInputs = with pkgs; [
          gcc
          mold
          pkg-config

          ffmpeg-headless
          pipewire
          htils.packages.${pkgs.stdenv.hostPlatform.system}.htils-threadsafe
          htils.packages.${pkgs.stdenv.hostPlatform.system}.htils-debug-threadsafe

          cheese.packages.${pkgs.stdenv.hostPlatform.system}.cheese
          cheese.packages.${pkgs.stdenv.hostPlatform.system}.cheese-debug

          bread.packages.${pkgs.stdenv.hostPlatform.system}.bread-wayland-release
          bread.packages.${pkgs.stdenv.hostPlatform.system}.bread-wayland-debug
          bread.packages.${pkgs.stdenv.hostPlatform.system}.bread-x11-release
          bread.packages.${pkgs.stdenv.hostPlatform.system}.bread-x11-debug
          butter.packages.${pkgs.stdenv.hostPlatform.system}.butter-wayland-release
          butter.packages.${pkgs.stdenv.hostPlatform.system}.butter-wayland-debug
          butter.packages.${pkgs.stdenv.hostPlatform.system}.butter-x11-release
          butter.packages.${pkgs.stdenv.hostPlatform.system}.butter-x11-debug

          mozzarella.packages.${pkgs.stdenv.hostPlatform.system}.mozzarella
          mozzarella.packages.${pkgs.stdenv.hostPlatform.system}.mozzarella-debug
          
          vulkan-headers
          vulkan-validation-layers
          vulkan-loader
          libxcb-wm
          libxcb-cursor
          libxcb
          libxkbcommon
          wayland

          harfbuzz
          freetype
          fribidi
        ];

        packages = with pkgs; [
          clang-tools
          pandoc
          doxygen
          conjure.packages.${pkgs.stdenv.hostPlatform.system}.default
          rom
        ];

        shellHook = ''
          export VK_LAYER_PATH="${pkgs.vulkan-validation-layers}/share/vulkan/explicit_layer.d''${VK_LAYER_PATH:+:}$VK_LAYER_PATH"
          export LD_LIBRARY_PATH="${pkgs.vulkan-loader}/lib''${LD_LIBRARY_PATH:+:}$LD_LIBRARY_PATH"
        '';
      };
    });
  };
}
