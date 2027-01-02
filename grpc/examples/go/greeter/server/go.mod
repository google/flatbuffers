module github.com/google/flatbuffers/grpc/examples/go/greeter/server

go 1.26.0

replace github.com/google/flatbuffers/grpc/examples/go/greeter/models v0.0.0 => ../models

require (
	github.com/google/flatbuffers v26.12.11+incompatible
	github.com/google/flatbuffers/grpc/examples/go/greeter/models v0.0.0
	google.golang.org/grpc v1.86.0
)

require (
	golang.org/x/net v0.65.0 // indirect
	golang.org/x/sys v0.51.0 // indirect
	golang.org/x/text v0.45.0 // indirect
	google.golang.org/genproto/googleapis/rpc v0.0.0-20260921155816-b14227669459 // indirect
	google.golang.org/protobuf v1.36.12 // indirect
)
