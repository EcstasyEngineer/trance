// What a screen reader is told: every control with its name, what it is, and what can be done with it. One flat list under the window, in
// the order of the page, which is also the order of Tab.
#include <Windows.h>
#include <ole2.h>
#include <uiautomation.h>

#include <algorithm>
#include <atomic>
#include <cmath>

#include "menu/window.h"

namespace menu {

using ui::Id;
using ui::Node;
using ui::Role;
using NK = Node::Kind;

class Reader {
public:
    explicit Reader(Window& w) : window(&w) { com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)); }
    void hold() { ++users; }
    void release() {
        if (--users == 0) delete this;
    }
    // None once the window is gone.
    Window* window;
    std::vector<Id> all;
    std::vector<std::string> said;
    Id focus = 0;
    bool com;

    void list() {
        all.clear();
        const std::vector<Node>& nodes = window->scene().nodes();
        for (size_t i = 0; i < nodes.size();) {
            const Node& n = nodes[i];
            if (n.role != Role::None) all.push_back(n.id);
            // What a large button is made of is not said again.
            i = n.role != Role::None ? n.end : i + 1;
        }
    }

private:
    ~Reader() {
        if (com) CoUninitialize();
    }
    std::atomic<long> users = 1;
};

namespace {

BSTR text_of_reader(std::string_view s) {
    const std::wstring w = wide(s);
    return SysAllocStringLen(w.data(), static_cast<UINT>(w.size()));
}

class Element final : public IRawElementProviderSimple,
                      public IRawElementProviderFragment,
                      public IRawElementProviderFragmentRoot,
                      public IInvokeProvider,
                      public IToggleProvider,
                      public ISelectionItemProvider,
                      public IValueProvider,
                      public IRangeValueProvider {
public:
    // `id` 0 is the window itself.
    Element(Reader* r, Id id) : r_(r), id_(id) { r->hold(); }

    // --- IUnknown ---
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        *out = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IRawElementProviderSimple)) *out = static_cast<IRawElementProviderSimple*>(this);
        else if (iid == __uuidof(IRawElementProviderFragment)) *out = static_cast<IRawElementProviderFragment*>(this);
        else if (iid == __uuidof(IRawElementProviderFragmentRoot) && id_ == 0) *out = static_cast<IRawElementProviderFragmentRoot*>(this);
        else if (iid == __uuidof(IInvokeProvider)) *out = static_cast<IInvokeProvider*>(this);
        else if (iid == __uuidof(IToggleProvider)) *out = static_cast<IToggleProvider*>(this);
        else if (iid == __uuidof(ISelectionItemProvider)) *out = static_cast<ISelectionItemProvider*>(this);
        else if (iid == __uuidof(IValueProvider)) *out = static_cast<IValueProvider*>(this);
        else if (iid == __uuidof(IRangeValueProvider)) *out = static_cast<IRangeValueProvider*>(this);
        if (!*out) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const long n = --refs_;
        if (n == 0) delete this;
        return static_cast<ULONG>(n);
    }

    // --- IRawElementProviderSimple ---
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) override {
        *out = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** out) override {
        *out = nullptr;
        const Node* n = node();
        if (!n) return S_OK;
        const Role role = n->role;
        const bool has = (pattern == UIA_InvokePatternId && role == Role::Button) || (pattern == UIA_TogglePatternId && role == Role::Switch) ||
                         (pattern == UIA_SelectionItemPatternId && (role == Role::Choice || role == Role::Radio)) || (pattern == UIA_ValuePatternId && (role == Role::Field || role == Role::Editor)) ||
                         (pattern == UIA_RangeValuePatternId && role == Role::Slider);
        if (!has) return S_OK;
        AddRef();
        *out = pattern == UIA_InvokePatternId          ? static_cast<IUnknown*>(static_cast<IInvokeProvider*>(this))
               : pattern == UIA_TogglePatternId        ? static_cast<IUnknown*>(static_cast<IToggleProvider*>(this))
               : pattern == UIA_SelectionItemPatternId ? static_cast<IUnknown*>(static_cast<ISelectionItemProvider*>(this))
               : pattern == UIA_ValuePatternId         ? static_cast<IUnknown*>(static_cast<IValueProvider*>(this))
                                                       : static_cast<IUnknown*>(static_cast<IRangeValueProvider*>(this));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID what, VARIANT* out) override {
        VariantInit(out);
        const Node* n = node();
        if (!n) return id_ == 0 ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
        const auto flag = [&](bool on) {
            out->vt = VT_BOOL;
            out->boolVal = on ? VARIANT_TRUE : VARIANT_FALSE;
        };
        switch (what) {
            case UIA_NamePropertyId:
                out->vt = VT_BSTR;
                out->bstrVal = text_of_reader(scene().spoken(*n));
                break;
            case UIA_ControlTypePropertyId: {
                out->vt = VT_I4;
                switch (n->role) {
                    case Role::Button:
                    case Role::Switch: out->lVal = UIA_ButtonControlTypeId; break;
                    case Role::Choice: out->lVal = UIA_ListItemControlTypeId; break;
                    case Role::Radio: out->lVal = UIA_RadioButtonControlTypeId; break;
                    case Role::Slider: out->lVal = UIA_SliderControlTypeId; break;
                    case Role::Field: out->lVal = UIA_EditControlTypeId; break;
                    case Role::Editor: out->lVal = UIA_DocumentControlTypeId; break;
                    case Role::Image: out->lVal = UIA_ImageControlTypeId; break;
                    default: out->lVal = UIA_TextControlTypeId; break;
                }
                break;
            }
            case UIA_HeadingLevelPropertyId:
                if (n->role == Role::Heading) {
                    out->vt = VT_I4;
                    out->lVal = HeadingLevel1;
                }
                break;
            case UIA_LiveSettingPropertyId:
                if (n->role == Role::Live) {
                    out->vt = VT_I4;
                    out->lVal = Polite;
                }
                break;
            case UIA_IsKeyboardFocusablePropertyId: flag(n->takes()); break;
            case UIA_HasKeyboardFocusPropertyId: flag(scene().focused() == n && ::GetFocus() == r_->window->hwnd()); break;
            case UIA_IsEnabledPropertyId:
            case UIA_IsControlElementPropertyId:
            case UIA_IsContentElementPropertyId: flag(true); break;
            case UIA_IsOffscreenPropertyId: flag(n->at.cut(n->clip).h <= 0); break;
            default: break;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override {
        *out = nullptr;
        return id_ == 0 && r_->window ? UiaHostProviderFromHwnd(r_->window->hwnd(), out) : S_OK;
    }

    // --- IRawElementProviderFragment ---
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection to, IRawElementProviderFragment** out) override {
        *out = nullptr;
        if (!r_->window) return UIA_E_ELEMENTNOTAVAILABLE;
        r_->list();
        const std::vector<Id>& all = r_->all;
        if (id_ == 0) {
            if (all.empty()) return S_OK;
            if (to == NavigateDirection_FirstChild) *out = new Element(r_, all.front());
            if (to == NavigateDirection_LastChild) *out = new Element(r_, all.back());
            return S_OK;
        }
        if (to == NavigateDirection_Parent) *out = new Element(r_, 0);
        const auto at = std::find(all.begin(), all.end(), id_);
        if (at == all.end()) return S_OK;
        if (to == NavigateDirection_NextSibling && at + 1 != all.end()) *out = new Element(r_, at[1]);
        if (to == NavigateDirection_PreviousSibling && at != all.begin()) *out = new Element(r_, at[-1]);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override {
        *out = nullptr;
        if (id_ == 0) return S_OK;
        const int parts[] = {UiaAppendRuntimeId, static_cast<int>(id_), static_cast<int>(id_ >> 32)};
        *out = SafeArrayCreateVector(VT_I4, 0, 3);
        if (!*out) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 3; ++i) SafeArrayPutElement(*out, &i, const_cast<int*>(&parts[i]));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) override {
        *out = {};
        const Node* n = node();
        if (!n) return id_ == 0 ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
        const ui::Rect r = n->at.cut(n->clip);
        const float s = r_->window->scale();
        POINT p{};
        ClientToScreen(r_->window->hwnd(), &p);
        *out = {p.x + r.x * s, p.y + r.y * s, r.w * s, r.h * s};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override {
        *out = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFocus() override {
        const Node* n = node();
        if (!n || !n->takes()) return S_OK;
        scene().focus(id_, true);
        ::SetFocus(r_->window->hwnd());
        r_->window->redraw();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override {
        *out = new Element(r_, 0);
        return S_OK;
    }

    // --- IRawElementProviderFragmentRoot ---
    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override {
        *out = nullptr;
        if (!r_->window) return UIA_E_ELEMENTNOTAVAILABLE;
        POINT p{std::lround(x), std::lround(y)};
        ScreenToClient(r_->window->hwnd(), &p);
        const float s = r_->window->scale();
        r_->list();
        for (const Id id : r_->all) {
            const Node* n = scene().find(id);
            if (n && n->at.cut(n->clip).has(static_cast<float>(p.x) / s, static_cast<float>(p.y) / s)) {
                *out = new Element(r_, id);
                break;
            }
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) override {
        *out = nullptr;
        if (const Node* n = r_->window ? scene().focused() : nullptr) *out = new Element(r_, n->id);
        return S_OK;
    }

    // --- What can be done ---
    HRESULT STDMETHODCALLTYPE Invoke() override {
        return act([&](std::vector<Act>& acts) { return scene().press(id_, acts); });
    }
    HRESULT STDMETHODCALLTYPE Toggle() override { return Invoke(); }
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* out) override {
        const Node* n = node();
        *out = n && n->on ? ToggleState_On : ToggleState_Off;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Select() override { return Invoke(); }
    HRESULT STDMETHODCALLTYPE AddToSelection() override { return Invoke(); }
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) override {
        const Node* n = node();
        *out = n && n->on;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) override {
        *out = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR text) override {
        return act([&](std::vector<Act>& acts) { return scene().write(id_, narrow(text), acts); });
    }
    HRESULT STDMETHODCALLTYPE get_Value(BSTR* out) override {
        const Node* n = node();
        *out = text_of_reader(n ? scene().value(*n) : std::string_view());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* out) override {
        *out = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetValue(double x) override {
        return act([&](std::vector<Act>& acts) { return scene().slide(id_, static_cast<float>(x), acts); });
    }
    HRESULT STDMETHODCALLTYPE get_Value(double* out) override { return slider(out, [](const ui::Scene::Slide& s) { return s.value; }); }
    HRESULT STDMETHODCALLTYPE get_Maximum(double* out) override { return slider(out, [](const ui::Scene::Slide& s) { return s.range.hi; }); }
    HRESULT STDMETHODCALLTYPE get_Minimum(double* out) override { return slider(out, [](const ui::Scene::Slide& s) { return s.range.lo; }); }
    HRESULT STDMETHODCALLTYPE get_LargeChange(double* out) override { return slider(out, [](const ui::Scene::Slide& s) { return s.range.step * 10; }); }
    HRESULT STDMETHODCALLTYPE get_SmallChange(double* out) override { return slider(out, [](const ui::Scene::Slide& s) { return s.range.step; }); }

private:
    ~Element() { r_->release(); }
    ui::Scene& scene() const { return r_->window->scene(); }
    const Node* node() const { return id_ && r_->window ? scene().find(id_) : nullptr; }
    template <class F>
    HRESULT act(F&& what) {
        if (!node()) return UIA_E_ELEMENTNOTAVAILABLE;
        std::vector<Act> acts;
        if (!what(acts)) return UIA_E_INVALIDOPERATION;
        r_->window->carry_out(std::move(acts));
        if (r_->window) r_->window->redraw();
        // The thread waits for messages, and this was none.
        if (r_->window) PostMessageW(r_->window->hwnd(), WM_NULL, 0, 0);
        return S_OK;
    }
    template <class F>
    HRESULT slider(double* out, F&& part) {
        *out = 0;
        const Node* n = node();
        if (!n || n->kind != NK::Slider) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = part(scene().slide_of(*n));
        return S_OK;
    }

    std::atomic<long> refs_ = 1;
    Reader* r_;
    Id id_;
};

void raise(Reader* r, Id id, EVENTID what) {
    auto* e = new Element(r, id);
    UiaRaiseAutomationEvent(e, what);
    e->Release();
}

}  // namespace

Reader* reader_for(Window& w) { return new Reader(w); }

LRESULT answer_reader(Reader* r, HWND hwnd, WPARAM w, LPARAM l) {
    auto* root = new Element(r, 0);
    const LRESULT answer = UiaReturnRawElementProvider(hwnd, w, l, root);
    root->Release();
    return answer;
}

// The page was said anew: what of it is news.
void tell_reader(Reader* r) {
    if (!UiaClientsAreListening()) return;
    const std::vector<Id> before = std::move(r->all);
    r->list();
    if (before != r->all) {
        auto* root = new Element(r, 0);
        UiaRaiseStructureChangedEvent(root, StructureChangeType_ChildrenInvalidated, nullptr, 0);
        root->Release();
    }
    const ui::Scene& scene = r->window->scene();
    std::vector<std::string> said;
    for (const Id id : r->all) {
        const Node* n = scene.find(id);
        if (!n || n->role != Role::Live) continue;
        said.emplace_back(scene.words(*n));
        if (std::find(r->said.begin(), r->said.end(), said.back()) == r->said.end()) raise(r, id, UIA_LiveRegionChangedEventId);
    }
    r->said = std::move(said);
    const Node* f = scene.focused();
    if (const Id now = f ? f->id : 0; now != r->focus) {
        r->focus = now;
        if (now) raise(r, now, UIA_AutomationFocusChangedEventId);
    }
}

void drop_reader(Reader* r) {
    UiaReturnRawElementProvider(r->window->hwnd(), 0, 0, nullptr);
    r->window = nullptr;
    r->release();
}

}  // namespace menu
