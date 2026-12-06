#include <oa/dnn/dnn.hpp>

#include <iostream>

int main() {
  auto session = oa::dnn::createSession("null");
  if (!session) {
    std::cerr << session.status().message() << "\n";
    return 1;
  }
  std::cout << "backend=" << session->backend_name() << "\n";
  auto st = session->load("dummy.onnx");
  std::cout << "load => " << (st.ok() ? "ok" : st.message()) << "\n";
  return 0;
}
