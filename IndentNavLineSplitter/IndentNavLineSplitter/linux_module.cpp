#ifndef Py_LIMITED_API
#define Py_LIMITED_API 0x030B0000
#endif

#include <Python.h>

#include <cstdint>
#include <exception>
#include <future>
#include <memory>
#include <thread>
#include <vector>

#include "thread_pool.h"

static std::unique_ptr<ThreadPool> global_thread_pool;

static PyObject* hello(PyObject* /*self*/, PyObject* /*args*/) {
    return PyUnicode_FromString("Hello from C++!");
}

struct ChunkResult {
    Py_ssize_t codepoint_count;
    std::vector<Py_ssize_t> line_offsets;
};

static inline bool is_utf8_continuation(unsigned char b) {
    return (b & 0xC0) == 0x80;
}

static ChunkResult worker_func_utf8(
    const char* data,
    Py_ssize_t start,
    Py_ssize_t end,
    bool is_first_chunk
) {
    ChunkResult result;
    result.codepoint_count = 0;
    if (is_first_chunk) {
        result.line_offsets.push_back(0);
    }

    Py_ssize_t cp_index = 0;
    bool saw_cr = false;

    for (Py_ssize_t i = start; i < end; ++i) {
        unsigned char b = static_cast<unsigned char>(data[i]);
        if (is_utf8_continuation(b)) {
            continue;
        }
        if (b == '\n') {
            result.line_offsets.push_back(cp_index + 1);
            saw_cr = false;
        } else if (b == '\r') {
            if (saw_cr) {
                result.line_offsets.push_back(cp_index);
            }
            saw_cr = true;
        } else if (saw_cr) {
            result.line_offsets.push_back(cp_index);
            saw_cr = false;
        }
        ++cp_index;
    }

    if (saw_cr) {
        result.line_offsets.push_back(cp_index);
    }

    result.codepoint_count = cp_index;
    return result;
}

static std::vector<Py_ssize_t> find_offsets_fallback(PyObject* py_str, Py_ssize_t length) {
    std::vector<Py_ssize_t> line_offsets;
    line_offsets.push_back(0);
    bool saw_cr = false;
    for (Py_ssize_t i = 0; i < length; ++i) {
        Py_UCS4 c = PyUnicode_ReadChar(py_str, i);
        if (c == static_cast<Py_UCS4>(-1) && PyErr_Occurred()) {
            return {};
        }
        if (c == '\n') {
            line_offsets.push_back(i + 1);
            saw_cr = false;
        } else if (c == '\r') {
            if (saw_cr) {
                line_offsets.push_back(i);
            }
            saw_cr = true;
        } else if (saw_cr) {
            line_offsets.push_back(i);
            saw_cr = false;
        }
    }
    if (saw_cr) {
        line_offsets.push_back(length);
    }
    return line_offsets;
}

static constexpr Py_ssize_t CHUNK_SIZE = 500000;

static PyObject* find_line_offsets(PyObject* /*self*/, PyObject* args) {
    PyObject* py_str = nullptr;
    if (!PyArg_ParseTuple(args, "U", &py_str)) {
        return nullptr;
    }

    std::vector<Py_ssize_t> all_offsets;
    Py_ssize_t utf8_len = 0;
    const char* utf8 = PyUnicode_AsUTF8AndSize(py_str, &utf8_len);

    if (!utf8) {
        // E.g. string contains lone surrogates; fall back to GIL-held ReadChar scan.
        PyErr_Clear();
        Py_ssize_t length = PyUnicode_GetLength(py_str);
        if (length < 0) {
            return nullptr;
        }
        if (length == 0) {
            all_offsets.push_back(0);
        } else {
            all_offsets = find_offsets_fallback(py_str, length);
            if (all_offsets.empty() && PyErr_Occurred()) {
                return nullptr;
            }
        }
    } else if (utf8_len == 0) {
        all_offsets.push_back(0);
    } else if (utf8_len <= CHUNK_SIZE) {
        ChunkResult res = worker_func_utf8(utf8, 0, utf8_len, true);
        all_offsets = std::move(res.line_offsets);
    } else {
        std::vector<std::future<ChunkResult>> futures;
        Py_ssize_t start = 0;
        bool is_first = true;

        while (start < utf8_len) {
            Py_ssize_t end = start + CHUNK_SIZE;
            if (end >= utf8_len) {
                end = utf8_len;
            } else {
                // Align to a UTF-8 codepoint boundary.
                while (end < utf8_len && is_utf8_continuation(static_cast<unsigned char>(utf8[end]))) {
                    ++end;
                }
                // Keep CRLF sequences together within a single chunk.
                if (end < utf8_len && utf8[end] == '\n') {
                    ++end;
                }
            }
            futures.push_back(
                global_thread_pool->enqueue(worker_func_utf8, utf8, start, end, is_first)
            );
            is_first = false;
            start = end;
        }

        Py_ssize_t base_cp = 0;
        for (auto& future : futures) {
            try {
                ChunkResult res = future.get();
                for (Py_ssize_t local_off : res.line_offsets) {
                    all_offsets.push_back(base_cp + local_off);
                }
                base_cp += res.codepoint_count;
            } catch (const std::exception& ex) {
                PyErr_SetString(PyExc_RuntimeError, ex.what());
                return nullptr;
            }
        }
    }

    PyObject* py_list = PyList_New(static_cast<Py_ssize_t>(all_offsets.size()));
    if (!py_list) {
        return nullptr;
    }

    for (Py_ssize_t i = 0; i < static_cast<Py_ssize_t>(all_offsets.size()); ++i) {
        PyObject* num = PyLong_FromSsize_t(all_offsets[i]);
        if (!num) {
            Py_DECREF(py_list);
            return nullptr;
        }
        // PyList_SetItem steals a reference to num.
        if (PyList_SetItem(py_list, i, num) < 0) {
            Py_DECREF(py_list);
            return nullptr;
        }
    }

    return py_list;
}

static PyMethodDef MyMethods[] = {
    {"hello", hello, METH_NOARGS, "Returns a hello string."},
    {"find_line_offsets", find_line_offsets, METH_VARARGS, "Finds line offsets in a large string."},
    {nullptr, nullptr, 0, nullptr}
};

static struct PyModuleDef mymodule = {
    PyModuleDef_HEAD_INIT,
    "IndentNavLineSplitter",
    "C++ code for fast splitting text into lines for IndentNav Linux/Linda add-on.",
    -1,
    MyMethods,
    nullptr,
    nullptr,
    nullptr,
    nullptr
};

static void cleanup() {
    global_thread_pool.reset();
}

PyMODINIT_FUNC PyInit_IndentNavLineSplitter(void) {
    Py_AtExit(cleanup);
    if (!global_thread_pool) {
        size_t n = std::thread::hardware_concurrency();
        if (n == 0) {
            n = 4;
        }
        global_thread_pool = std::make_unique<ThreadPool>(n);
    }
    return PyModule_Create(&mymodule);
}
