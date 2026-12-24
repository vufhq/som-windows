#include "secrets.h"
#include <windows.h>
#include <dpapi.h>
#include "files.h"
#include "util.h"

namespace som::secrets {
namespace {

// Mixed into the encryption, so a secret saved under one name can't be passed off as another.
DATA_BLOB Entropy(std::string& text, std::string_view name) {
  text = "som.secrets/";
  text += name;
  return {(DWORD)text.size(), reinterpret_cast<BYTE*>(text.data())};
}

std::wstring Path(std::string_view name) {
  const std::wstring folder = files::Local();
  if (folder.empty() || !files::MakeFolder(folder + L"\\secrets")) return {};
  return folder + L"\\secrets\\" + Widen(name) + L".bin";
}

} // namespace

std::optional<std::string> Get(std::string_view name) {
  auto sealed = files::Read(Path(name));
  if (!sealed || sealed->empty()) return std::nullopt;
  std::string text;
  DATA_BLOB entropy = Entropy(text, name);
  DATA_BLOB in{(DWORD)sealed->size(), reinterpret_cast<BYTE*>(sealed->data())}, out{};
  if (!CryptUnprotectData(&in, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return std::nullopt;
  std::string value(reinterpret_cast<char*>(out.pbData), out.cbData);
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return value;
}

bool Set(std::string_view name, std::string_view value) {
  const std::wstring path = Path(name);
  if (path.empty()) return false;
  if (value.empty()) return files::Remove(path);
  std::string text;
  DATA_BLOB entropy = Entropy(text, name);
  DATA_BLOB in{(DWORD)value.size(), reinterpret_cast<BYTE*>(const_cast<char*>(value.data()))}, out{};
  if (!CryptProtectData(&in, L"som", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
  const bool ok = files::Write(path, {reinterpret_cast<char*>(out.pbData), out.cbData});
  LocalFree(out.pbData);
  return ok;
}

} // namespace som::secrets
