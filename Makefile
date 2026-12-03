compile = g++ -O2 -IC:/msys64/ucrt64/include
zstd = C:/msys64/ucrt64/lib/libzstd.a

all:
	mkdir -p build
	$(compile) src/replay.cpp -o build/replay.exe $(zstd)
	$(compile) src/server.cpp -o build/server.exe $(zstd) -lws2_32

demo:
	python -m hlsim demo

clean:
	rm -f build/replay.exe build/server.exe
