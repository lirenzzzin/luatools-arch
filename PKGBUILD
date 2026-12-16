# Maintainer: Engineer <workshop@local>
pkgname=luatools-arch
pkgver=0.1.0
pkgrel=1
pkgdesc="Native Arch port of Steam LuaTools — Lua manifest loader with inline hooks into steamclient.so"
arch=('x86_64')
url="local"
license=('MIT')
depends=('lua' 'glibc')
makedepends=('cmake' 'gcc' 'pkgconf')
optdepends=('steam: the whole point')
source=()
sha256sums=()

build() {
    cmake -S "$startdir" -B "$srcdir/build" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr
    cmake --build "$srcdir/build" -j"$(nproc)"
}

package() {
    DESTDIR="$pkgdir" cmake --install "$srcdir/build"

    install -Dm644 "$startdir/README.md"   "$pkgdir/usr/share/doc/$pkgname/README.md"
    install -Dm644 "$startdir/docs/API.md" "$pkgdir/usr/share/doc/$pkgname/API.md"
}
