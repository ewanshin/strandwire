// Generates the chat messages from ProtoLib/chat.proto. protoc comes from $PROTOC (bench/rust/build.sh
// points it at the main build's protoc).
//
// ProtoLib/chat.proto에서 chat 메시지를 만든다. protoc는 $PROTOC에서 온다(bench/rust/build.sh가 메인
// 빌드의 protoc를 가리킨다).
fn main() {
    let proto_dir = concat!(env!("CARGO_MANIFEST_DIR"), "/../../ProtoLib");
    let proto = format!("{proto_dir}/chat.proto");
    println!("cargo:rerun-if-changed={proto}");
    prost_build::compile_protos(&[proto], &[proto_dir]).expect("protoc");
}
