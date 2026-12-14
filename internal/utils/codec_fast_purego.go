//go:build !cgo

package utils

// cgoEnabled 报告当前构建是否带 C 加速。
//
// CGO_ENABLED=0 时（例如纯 Go 交叉编译、或目标机器没有 libjpeg/libwebp）
// 走原来的纯 Go 实现，功能完全一致，只是慢一些。
const cgoEnabled = false

// fastRestoreJPEG 在无 cgo 的构建里永远不接管，调用方直接走纯 Go 路径。
func fastRestoreJPEG(src, dst string, segments int) (handled bool, err error) {
	return false, nil
}
