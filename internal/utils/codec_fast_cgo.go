//go:build cgo

package utils

/*
#cgo linux pkg-config: libjpeg libwebp
#cgo darwin pkg-config: libjpeg libwebp
#cgo windows LDFLAGS: -ljpeg -lwebp

#include <stdlib.h>
int jm_restore_jpeg(const char *in, const char *out, int segments);
*/
import "C"

import (
	"fmt"
	"strings"
	"unsafe"
)

// cgoEnabled 报告当前构建是否带 C 加速。
const cgoEnabled = true

// fastRestoreJPEG 用 libjpeg-turbo / libwebp 完成「解码 → 分段重排 → 编码」。
//
// handled=false 表示输入格式不在加速范围内（png/bmp/gif/tiff 等），
// 调用方应回退到纯 Go 路径；handled=true 时 err 才是最终结果。
func fastRestoreJPEG(src, dst string, segments int) (handled bool, err error) {
	lower := strings.ToLower(src)
	if !strings.HasSuffix(lower, ".webp") &&
		!strings.HasSuffix(lower, ".jpg") &&
		!strings.HasSuffix(lower, ".jpeg") {
		return false, nil
	}

	cSrc := C.CString(src)
	defer C.free(unsafe.Pointer(cSrc))
	cDst := C.CString(dst)
	defer C.free(unsafe.Pointer(cDst))

	switch rc := C.jm_restore_jpeg(cSrc, cDst, C.int(segments)); {
	case rc == 1:
		return true, nil
	case rc == 0:
		return false, nil
	default:
		return true, fmt.Errorf("C 编解码失败（rc=%d）", int(rc))
	}
}
