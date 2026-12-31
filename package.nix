# WinSpeech for Speech Dispatcher, on NixOS and Sona Linux.
#
#   nix-build -E 'with import <nixpkgs> { config.allowUnfree = true; }; callPackage ./package.nix { }'
#
# What it installs:
#   bin/sd_winspeech               the Speech Dispatcher module (linux/)
#   bin/winspeech-say       says a text without Speech Dispatcher
#   bin/winspeech-voice-setup   adds the voice to your own Speech Dispatcher
#   bin/winspeech-settings  the engine's own settings
# nixos-module.nix adds the voice for everybody on a computer.
#
# License: this repository gives no license for the engine, which was rebuilt
# from a commercial program or carries data from one (README.md), so the
# package says "unfree". The files in linux/ are under the MIT license.
{ lib, stdenv, python3, coreutils, pipewire }:

stdenv.mkDerivation {
  pname = "winspeech-speechd";
  version = "1.0.0";
  src = lib.cleanSource ./.;

  nativeBuildInputs = [ python3 ];
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES CC=$CC libwsp.a
    $CC -std=gnu11 -O2 -Wall -Wextra -Ilinux -Iinclude -Isrc -o sd_winspeech \
      linux/sd_engine.c linux/adapter.c libwsp.a -lpthread -lm
    runHook postBuild
  '';

  doCheck = true;
  checkPhase = ''
    runHook preCheck
    make -j$NIX_BUILD_CORES CC=$CC check
    python3 linux/test_module.py ./sd_winspeech
    runHook postCheck
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 sd_winspeech $out/bin/sd_winspeech
    mkdir -p $out/libexec/speech-dispatcher-modules
    ln -s $out/bin/sd_winspeech $out/libexec/speech-dispatcher-modules/sd_winspeech
    install -Dm644 linux/winspeech.conf $out/etc/speech-dispatcher/modules/winspeech.conf
    for f in say settings voice-setup; do
      substitute linux/$f.sh $out/bin/winspeech-$f \
        --subst-var-by shell ${stdenv.shell} --subst-var out \
        --subst-var-by coreutils ${coreutils} \
        --subst-var-by module winspeech --subst-var-by command winspeech \
        --subst-var-by title "WinSpeech"
      chmod 755 $out/bin/winspeech-$f
    done
    mkdir -p $out/share/applications
    substitute linux/voice-setup.desktop $out/share/applications/winspeech-voice-setup.desktop \
      --subst-var-by command winspeech --subst-var-by title "WinSpeech"
    runHook postInstall
  '';

  passthru.speechdModules = [ "winspeech" ];

  meta = {
    description = "WinSpeech 3.0N (1997), an American English voice, for Speech Dispatcher";
    homepage = "https://github.com/joshknnd1982/winspeech-c89";
    license = lib.licenses.unfree;
    platforms = [ "x86_64-linux" ];
    mainProgram = "winspeech-say";
  };
}
