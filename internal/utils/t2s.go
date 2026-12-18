package utils

import (
	"strings"
	"sync"

	"github.com/longbridgeapp/opencc"
)

// 评论、作品名等是繁体居多（港台用户写的），渲染前按需转成简体。
//
// 用 opencc 的纯 Go 移植（embed 了词典，无 cgo、无外部文件）：
// t2s 是「繁体 → 简体」短语级转换（頭髮→头发、乾淨→干净、複雜→复杂）。
var (
	t2sOnce sync.Once
	t2sConv *opencc.OpenCC
)

func initT2S() {
	cc, err := opencc.New("t2s")
	if err == nil {
		t2sConv = cc
	}
}

// T2S 把繁体中文转成简体；初始化失败或输入为空时原样返回（不能让渲染失败）。
func T2S(s string) string {
	if s == "" {
		return s
	}
	t2sOnce.Do(initT2S)
	if t2sConv == nil {
		return s
	}
	out, err := t2sConv.Convert(s)
	if err != nil {
		return s
	}
	return out
}

// T2SHTML 只转换 HTML 片段的**文本部分**，标签与属性原样保留
// （评论正文里混着 <div style=...> 和 <img src=...>，不能把属性也翻了）。
func T2SHTML(html string) string {
	if html == "" || !strings.ContainsRune(html, '<') {
		return T2S(html)
	}
	var b strings.Builder
	b.Grow(len(html))
	for i := 0; i < len(html); {
		lt := strings.IndexByte(html[i:], '<')
		if lt < 0 {
			b.WriteString(T2S(html[i:]))
			break
		}
		b.WriteString(T2S(html[i : i+lt]))
		rest := html[i+lt:]
		gt := strings.IndexByte(rest, '>')
		if gt < 0 {
			b.WriteString(rest)
			break
		}
		b.WriteString(rest[:gt+1])
		i += lt + gt + 1
	}
	return b.String()
}
