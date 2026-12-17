// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/Nrbf.h>

#include <bit>
#include <cstring>

namespace zen::io::nrbf {

namespace {

constexpr int kMaxDepth = 64;
constexpr std::size_t kMaxObjects = 4'000'000;
constexpr std::size_t kMaxMembers = 4096;

enum class Record : std::uint8_t {
    SerializedStreamHeader = 0,
    ClassWithId = 1,
    SystemClassWithMembers = 2,
    ClassWithMembers = 3,
    SystemClassWithMembersAndTypes = 4,
    ClassWithMembersAndTypes = 5,
    BinaryObjectString = 6,
    BinaryArray = 7,
    MemberPrimitiveTyped = 8,
    MemberReference = 9,
    ObjectNull = 10,
    MessageEnd = 11,
    BinaryLibrary = 12,
    ObjectNullMultiple256 = 13,
    ObjectNullMultiple = 14,
    ArraySinglePrimitive = 15,
    ArraySingleObject = 16,
    ArraySingleString = 17,
};

[[noreturn]] void fail(const char* what) {
    throw FormatError(std::string("The file is damaged (") + what + ").");
}

std::size_t primitiveSize(Primitive t) {
    switch (t) {
    case Primitive::Boolean:
    case Primitive::Byte:
    case Primitive::SByte:
        return 1;
    case Primitive::Int16:
    case Primitive::UInt16:
        return 2;
    case Primitive::Int32:
    case Primitive::UInt32:
    case Primitive::Single:
        return 4;
    case Primitive::Int64:
    case Primitive::UInt64:
    case Primitive::Double:
    case Primitive::TimeSpan:
    case Primitive::DateTime:
        return 8;
    default:
        return 0; // variable (Char, Decimal, String) or invalid
    }
}

struct ClassInfo {
    std::string name;
    std::int32_t libraryId = 0;
    std::vector<std::string> names;
    std::vector<BinaryType> types;
    std::vector<Primitive> primitives; ///< per member, for Primitive/PrimitiveArray
};

class Reader {
public:
    Reader(ByteSpan data, std::size_t pos) : m_data(data), m_pos(pos) {}

    Stream run() {
        if (static_cast<Record>(u8()) != Record::SerializedStreamHeader) {
            fail("NRBF header missing");
        }
        m_stream.rootId = i32();
        i32(); // headerId
        const std::int32_t major = i32();
        const std::int32_t minor = i32();
        if (major != 1 || minor != 0) {
            fail("unknown NRBF version");
        }
        for (;;) {
            Value ignored;
            int consumed = 0;
            if (readRecord(ignored, consumed, 0)) {
                break;
            }
        }
        m_stream.end = m_pos;
        return std::move(m_stream);
    }

private:
    std::uint8_t u8() {
        need(1);
        return m_data[m_pos++];
    }
    std::int32_t i32() {
        need(4);
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            v |= std::uint32_t(m_data[m_pos + std::size_t(i)]) << (8 * i);
        }
        m_pos += 4;
        return static_cast<std::int32_t>(v);
    }
    std::uint64_t le(std::size_t n) {
        need(n);
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < n; ++i) {
            v |= std::uint64_t(m_data[m_pos + i]) << (8 * i);
        }
        m_pos += n;
        return v;
    }
    void need(std::size_t n) const {
        if (n > m_data.size() || m_pos > m_data.size() - n) {
            fail("unexpected end of file");
        }
    }
    std::string lps() {
        std::uint32_t length = 0;
        for (int shift = 0;; shift += 7) {
            if (shift > 28) {
                fail("invalid string length");
            }
            const std::uint8_t c = u8();
            length |= std::uint32_t(c & 0x7f) << shift;
            if (!(c & 0x80)) {
                break;
            }
        }
        need(length);
        std::string s(reinterpret_cast<const char*>(m_data.data() + m_pos), length);
        m_pos += length;
        return s;
    }
    std::int32_t count() {
        const std::int32_t n = i32();
        if (n < 0) {
            fail("negative count");
        }
        return n;
    }

    Value readPrimitive(Primitive t) {
        Value v;
        switch (t) {
        case Primitive::Boolean:
            v.kind = Value::Kind::Bool;
            v.boolean = u8() != 0;
            break;
        case Primitive::Byte:
        case Primitive::UInt16:
        case Primitive::UInt32:
        case Primitive::UInt64:
            v.kind = Value::Kind::UInt;
            v.unsignedInteger = le(primitiveSize(t));
            v.integer = static_cast<std::int64_t>(v.unsignedInteger);
            break;
        case Primitive::SByte:
            v.kind = Value::Kind::Int;
            v.integer = static_cast<std::int8_t>(u8());
            break;
        case Primitive::Int16:
            v.kind = Value::Kind::Int;
            v.integer = static_cast<std::int16_t>(le(2));
            break;
        case Primitive::Int32:
            v.kind = Value::Kind::Int;
            v.integer = static_cast<std::int32_t>(le(4));
            break;
        case Primitive::Int64:
        case Primitive::TimeSpan:
        case Primitive::DateTime:
            v.kind = Value::Kind::Int;
            v.integer = static_cast<std::int64_t>(le(8));
            break;
        case Primitive::Single: {
            v.kind = Value::Kind::Double;
            v.real = std::bit_cast<float>(static_cast<std::uint32_t>(le(4)));
            break;
        }
        case Primitive::Double:
            v.kind = Value::Kind::Double;
            v.real = std::bit_cast<double>(le(8));
            break;
        case Primitive::Char: { // UTF-8, 1–4 Bytes
            const std::uint8_t c = u8();
            const int extra = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
            v.kind = Value::Kind::String;
            v.text.push_back(char(c));
            for (int i = 0; i < extra; ++i) {
                v.text.push_back(char(u8()));
            }
            break;
        }
        case Primitive::Decimal:
        case Primitive::String:
            v.kind = Value::Kind::String;
            v.text = lps();
            break;
        default:
            fail("unknown primitive type");
        }
        return v;
    }

    void readTypes(ClassInfo& info) {
        const std::size_t n = info.names.size();
        info.types.resize(n);
        info.primitives.assign(n, Primitive::Null);
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint8_t t = u8();
            if (t > 7) {
                fail("unknown member type");
            }
            info.types[i] = static_cast<BinaryType>(t);
        }
        for (std::size_t i = 0; i < n; ++i) {
            switch (info.types[i]) {
            case BinaryType::Primitive:
            case BinaryType::PrimitiveArray:
                info.primitives[i] = static_cast<Primitive>(u8());
                break;
            case BinaryType::SystemClass:
                lps();
                break;
            case BinaryType::Class:
                lps();
                i32();
                break;
            default:
                break;
            }
        }
    }

    ClassInfo readClassInfo(std::int32_t& id) {
        ClassInfo info;
        id = i32();
        info.name = lps();
        const std::int32_t n = count();
        if (std::size_t(n) > kMaxMembers) {
            fail("too many members");
        }
        for (std::int32_t i = 0; i < n; ++i) {
            info.names.push_back(lps());
        }
        return info;
    }

    std::shared_ptr<Object> registerObject(std::int32_t id) {
        if (m_stream.objects.size() >= kMaxObjects) {
            fail("too many objects");
        }
        auto obj = std::make_shared<Object>();
        obj->id = id;
        m_stream.objects[id] = obj;
        m_stream.objectOrder.push_back(id);
        return obj;
    }

    /// Values of several elements/members; ObjectNullMultiple counts for several.
    void readValues(std::vector<Value>& out, std::size_t n, int depth) {
        while (out.size() < n) {
            Value v;
            int nulls = 0;
            if (readRecord(v, nulls, depth + 1)) {
                fail("MessageEnd in the wrong place");
            }
            if (nulls > 0) {
                if (std::size_t(nulls) > n - out.size()) {
                    fail("too many null values");
                }
                out.insert(out.end(), std::size_t(nulls), Value{});
            } else {
                out.push_back(std::move(v));
            }
        }
    }

    void readClassBody(Object& obj, const ClassInfo& info, int depth) {
        obj.className = info.name;
        obj.libraryId = info.libraryId;
        obj.memberNames = info.names;
        const std::size_t n = info.names.size();
        obj.members.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            if (!info.types.empty() && info.types[i] == BinaryType::Primitive) {
                obj.members.push_back(readPrimitive(info.primitives[i]));
                continue;
            }
            Value v;
            int nulls = 0;
            if (readRecord(v, nulls, depth + 1)) {
                fail("MessageEnd in the wrong place");
            }
            if (nulls > 0) { // several null members in a row
                if (std::size_t(nulls) > n - i) {
                    fail("too many null values");
                }
                for (int k = 0; k < nulls; ++k) {
                    obj.members.emplace_back();
                }
                i += std::size_t(nulls) - 1;
                continue;
            }
            obj.members.push_back(std::move(v));
        }
    }

    /// Reads a record. Returns true at MessageEnd. `nulls` > 0 for ObjectNullMultiple.
    bool readRecord(Value& out, int& nulls, int depth) {
        if (depth > kMaxDepth) {
            fail("nested too deeply");
        }
        nulls = 0;
        const auto type = static_cast<Record>(u8());
        switch (type) {
        case Record::MessageEnd:
            return true;
        case Record::BinaryLibrary: {
            const std::int32_t id = i32();
            m_stream.libraries[id] = lps();
            return readRecord(out, nulls, depth);
        }
        case Record::ClassWithId: {
            const std::int32_t id = i32();
            const std::int32_t metadata = i32();
            const auto it = m_classes.find(metadata);
            if (it == m_classes.end()) {
                fail("unknown class reference");
            }
            const ClassInfo info = it->second;
            auto obj = registerObject(id);
            readClassBody(*obj, info, depth);
            out = inlineValue(obj);
            return false;
        }
        case Record::SystemClassWithMembers:
        case Record::ClassWithMembers:
        case Record::SystemClassWithMembersAndTypes:
        case Record::ClassWithMembersAndTypes: {
            std::int32_t id = 0;
            ClassInfo info = readClassInfo(id);
            if (type == Record::SystemClassWithMembersAndTypes || type == Record::ClassWithMembersAndTypes) {
                readTypes(info);
            }
            if (type == Record::ClassWithMembers || type == Record::ClassWithMembersAndTypes) {
                info.libraryId = i32();
            }
            if (info.types.empty() && !info.names.empty()) {
                fail("classes without type information are not supported");
            }
            m_classes[id] = info;
            auto obj = registerObject(id);
            readClassBody(*obj, info, depth);
            out = inlineValue(obj);
            return false;
        }
        case Record::BinaryObjectString: {
            const std::int32_t id = i32();
            out.kind = Value::Kind::String;
            out.reference = id;
            out.text = lps();
            m_stream.strings[id] = out.text;
            return false;
        }
        case Record::MemberPrimitiveTyped:
            out = readPrimitive(static_cast<Primitive>(u8()));
            return false;
        case Record::MemberReference:
            out.kind = Value::Kind::Reference;
            out.reference = i32();
            return false;
        case Record::ObjectNull:
            out = {};
            return false;
        case Record::ObjectNullMultiple256:
            nulls = u8();
            return false;
        case Record::ObjectNullMultiple:
            nulls = count();
            return false;
        case Record::ArraySinglePrimitive: {
            const std::int32_t id = i32();
            const std::int32_t n = count();
            const auto t = static_cast<Primitive>(u8());
            auto obj = registerObject(id);
            obj->isArray = true;
            obj->elementType = t;
            const std::size_t size = primitiveSize(t);
            if (size > 0) {
                need(std::size_t(n) * size);
                obj->primitiveData.assign(m_data.begin() + std::ptrdiff_t(m_pos),
                                          m_data.begin() + std::ptrdiff_t(m_pos + std::size_t(n) * size));
                m_pos += std::size_t(n) * size;
            } else {
                for (std::int32_t i = 0; i < n; ++i) {
                    obj->elements.push_back(readPrimitive(t));
                }
            }
            out = inlineValue(obj);
            return false;
        }
        case Record::ArraySingleObject:
        case Record::ArraySingleString: {
            const std::int32_t id = i32();
            const std::int32_t n = count();
            if (std::size_t(n) > m_data.size() - m_pos) { // every element needs at least one byte
                fail("array too long");
            }
            auto obj = registerObject(id);
            obj->isArray = true;
            readValues(obj->elements, std::size_t(n), depth);
            out = inlineValue(obj);
            return false;
        }
        case Record::BinaryArray: {
            const std::int32_t id = i32();
            const std::uint8_t kind = u8();
            const std::int32_t rank = count();
            if (rank < 1 || rank > 32) {
                fail("invalid array rank");
            }
            std::uint64_t total = 1;
            for (std::int32_t i = 0; i < rank; ++i) {
                total *= std::uint64_t(count());
                if (total > m_data.size()) {
                    fail("array too large");
                }
            }
            if (kind >= 3 && kind <= 5) { // with lower bounds
                for (std::int32_t i = 0; i < rank; ++i) {
                    i32();
                }
            }
            const std::uint8_t elem = u8();
            Primitive prim = Primitive::Null;
            std::string elemClass;
            if (elem == 0 || elem == 7) {
                prim = static_cast<Primitive>(u8());
            } else if (elem == 3) {
                elemClass = lps();
            } else if (elem == 4) {
                elemClass = lps();
                i32();
            }
            auto obj = registerObject(id);
            obj->isArray = true;
            obj->className = elemClass;
            if (elem == 0) {
                obj->elementType = prim;
                for (std::uint64_t i = 0; i < total; ++i) {
                    obj->elements.push_back(readPrimitive(prim));
                }
            } else {
                readValues(obj->elements, std::size_t(total), depth);
            }
            out = inlineValue(obj);
            return false;
        }
        default:
            fail("unknown record type");
        }
    }

    static Value inlineValue(const std::shared_ptr<Object>& obj) {
        Value v;
        v.kind = Value::Kind::Inline;
        v.reference = obj->id;
        v.object = obj;
        return v;
    }

    ByteSpan m_data;
    std::size_t m_pos;
    Stream m_stream;
    std::map<std::int32_t, ClassInfo> m_classes;
};

} // namespace

std::int64_t Value::asInt() const {
    switch (kind) {
    case Kind::Int:
    case Kind::UInt:
        return integer;
    case Kind::Bool:
        return boolean ? 1 : 0;
    case Kind::Double:
        return static_cast<std::int64_t>(real);
    default:
        return 0;
    }
}

bool Value::asBool() const { return kind == Kind::Bool ? boolean : asInt() != 0; }

const Value* Object::member(std::string_view name) const {
    for (std::size_t i = 0; i < memberNames.size() && i < members.size(); ++i) {
        if (memberNames[i] == name) {
            return &members[i];
        }
    }
    return nullptr;
}

const Object* Stream::object(std::int32_t id) const {
    const auto it = objects.find(id);
    return it == objects.end() ? nullptr : it->second.get();
}

const Object* Stream::resolve(const Value* value) const {
    if (!value) {
        return nullptr;
    }
    if (value->kind == Value::Kind::Inline) {
        return value->object.get();
    }
    if (value->kind == Value::Kind::Reference) {
        return object(value->reference);
    }
    return nullptr;
}

std::string Stream::string(const Value* value) const {
    if (!value) {
        return {};
    }
    if (value->kind == Value::Kind::String) {
        return value->text;
    }
    if (value->kind == Value::Kind::Reference) {
        const auto it = strings.find(value->reference);
        return it == strings.end() ? std::string() : it->second;
    }
    return {};
}

Stream read(ByteSpan data, std::size_t offset) { return Reader(data, offset).run(); }

// --- Writer -------------------------------------------------------------------------------------

Writer::Writer() = default;

void Writer::i32(std::int32_t v) {
    const auto u = static_cast<std::uint32_t>(v);
    for (int i = 0; i < 4; ++i) {
        m_out.push_back(static_cast<std::uint8_t>(u >> (8 * i)));
    }
}

void Writer::lps(std::string_view s) {
    auto n = static_cast<std::uint32_t>(s.size());
    do {
        std::uint8_t c = n & 0x7f;
        n >>= 7;
        if (n) {
            c |= 0x80;
        }
        u8(c);
    } while (n);
    m_out.insert(m_out.end(), s.begin(), s.end());
}

void Writer::header(std::int32_t rootId) {
    u8(std::uint8_t(Record::SerializedStreamHeader));
    i32(rootId);
    i32(-1);
    i32(1);
    i32(0);
}

std::int32_t Writer::libraryId(const std::string& name) {
    const auto it = m_libraries.find(name);
    if (it != m_libraries.end()) {
        return it->second;
    }
    const std::int32_t id = m_nextLibraryId++;
    u8(std::uint8_t(Record::BinaryLibrary));
    i32(id);
    lps(name);
    m_libraries[name] = id;
    return id;
}

void Writer::beginClass(std::int32_t id, const ClassDef& def) {
    const auto known = m_classIds.find(def.name);
    if (known != m_classIds.end()) {
        u8(std::uint8_t(Record::ClassWithId));
        i32(id);
        i32(known->second);
        return;
    }
    // Libraries must precede the record that names them.
    const std::int32_t lib = def.library.empty() ? 0 : libraryId(def.library);
    std::vector<std::int32_t> memberLibs;
    for (const MemberDef& m : def.members) {
        memberLibs.push_back(m.type == BinaryType::Class ? libraryId(m.library) : 0);
    }
    u8(std::uint8_t(def.library.empty() ? Record::SystemClassWithMembersAndTypes : Record::ClassWithMembersAndTypes));
    i32(id);
    lps(def.name);
    i32(std::int32_t(def.members.size()));
    for (const MemberDef& m : def.members) {
        lps(m.name);
    }
    for (const MemberDef& m : def.members) {
        u8(std::uint8_t(m.type));
    }
    for (std::size_t i = 0; i < def.members.size(); ++i) {
        const MemberDef& m = def.members[i];
        switch (m.type) {
        case BinaryType::Primitive:
        case BinaryType::PrimitiveArray:
            u8(std::uint8_t(m.primitive));
            break;
        case BinaryType::SystemClass:
            lps(m.className);
            break;
        case BinaryType::Class:
            lps(m.className);
            i32(memberLibs[i]);
            break;
        default:
            break;
        }
    }
    if (!def.library.empty()) {
        i32(lib);
    }
    m_classIds[def.name] = id;
}

void Writer::primitive(bool v) { u8(v ? 1 : 0); }
void Writer::primitive(std::int32_t v) { i32(v); }
void Writer::primitive(std::int64_t v) {
    const auto u = static_cast<std::uint64_t>(v);
    for (int i = 0; i < 8; ++i) {
        m_out.push_back(static_cast<std::uint8_t>(u >> (8 * i)));
    }
}
void Writer::primitive(std::uint8_t v) { u8(v); }

void Writer::string(std::int32_t id, std::string_view text) {
    u8(std::uint8_t(Record::BinaryObjectString));
    i32(id);
    lps(text);
}

void Writer::reference(std::int32_t id) {
    u8(std::uint8_t(Record::MemberReference));
    i32(id);
}

void Writer::null() { u8(std::uint8_t(Record::ObjectNull)); }

void Writer::nullMultiple(std::int32_t count) {
    if (count <= 0) {
        return;
    }
    if (count == 1) {
        null();
    } else if (count < 256) {
        u8(std::uint8_t(Record::ObjectNullMultiple256));
        u8(std::uint8_t(count));
    } else {
        u8(std::uint8_t(Record::ObjectNullMultiple));
        i32(count);
    }
}

void Writer::arraySingleObject(std::int32_t id, std::int32_t length) {
    u8(std::uint8_t(Record::ArraySingleObject));
    i32(id);
    i32(length);
}

void Writer::binaryArrayOfSystemClass(std::int32_t id, std::int32_t length, std::string_view elementClass) {
    u8(std::uint8_t(Record::BinaryArray));
    i32(id);
    u8(0); // Single
    i32(1);
    i32(length);
    u8(std::uint8_t(BinaryType::SystemClass));
    lps(elementClass);
}

void Writer::messageEnd() { u8(std::uint8_t(Record::MessageEnd)); }

} // namespace zen::io::nrbf
