; RUN: llc -mtriple=linx64v5 -mcpu=janus -filetype=obj %s -o %t.o
declare void @external(ptr)
define void @runtime(ptr %constructor, ptr %p) {
  call void %constructor()
  call void @external(ptr %p)
  ret void
}
