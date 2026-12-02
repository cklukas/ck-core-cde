PORTNAME=	ck-core-fs-lib
DISTVERSION=	0.5.0
CATEGORIES=	sysutils

MAINTAINER=	cklukas@users.noreply.github.com
COMMENT=	CK Core headless filesystem synchronization, trash, and search engine
WWW=		https://github.com/cklukas/ck-core-fs-lib

LICENSE=	LGPL20+

USES=		cmake compiler:c++20-lang pkgconfig
USE_GITHUB=	yes
GH_ACCOUNT=	cklukas
GH_PROJECT=	ck-core-fs-lib
# No 0.5.0 release tag exists; build the revision CDE pins in .ckgit/fs-revision.
GH_TAGNAME=	edd7db6a2bcbf3ea15cfc0d32be31ddc837321e8
USE_LDCONFIG=	/usr/dt/lib

PREFIX=		/usr/dt
CMAKE_ARGS=	-DCMAKE_INSTALL_PREFIX=/usr/dt \
		-DCMAKE_INSTALL_LIBDIR=lib \
		-DCMAKE_INSTALL_RPATH=/usr/dt/lib \
		-DCK_CORE_FS_BUILD_BROWSER=OFF \
		-DBUILD_TESTING=OFF

.include <bsd.port.mk>
