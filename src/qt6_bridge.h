#pragma once

#include <windows.h>
#include <stdint.h>
#include <cstring>
#include <string>

struct Qt6ArrayData {
	void *d;
	void *ptr;
	int64_t size;
};

struct Qt6Connection {
	void *d_ptr;
};

struct Qt6MetaMethod {
	const void *mobj;
	uint64_t handle;
};

struct Qt6SlotObjectBase {
	volatile LONG m_ref;
	void (*m_impl)(int which, Qt6SlotObjectBase *this_, void *r, void **a, bool *ret);
};

struct Qt6ClickSlot : public Qt6SlotObjectBase {
	void (*cb)(void *);
	void *user_data;

	static void Impl(int which, Qt6SlotObjectBase *this_, void *r, void **a, bool *ret) {
		(void)r; (void)a;
		auto *self = static_cast<Qt6ClickSlot *>(this_);
		switch (which) {
		case 0: // Destroy
			delete self;
			break;
		case 1: // Call
			if (self->cb) self->cb(self->user_data);
			break;
		case 2: // Compare
			if (ret) *ret = false;
			break;
		default:
			break;
		}
	}

	Qt6ClickSlot(void (*callback)(void *), void *ud) {
		m_ref = 1;
		m_impl = &Impl;
		cb = callback;
		user_data = ud;
	}
};

// Qt Alignment / EchoMode / ImageFormat constants
constexpr int QT_ALIGN_LEFT     = 0x0001;
constexpr int QT_ALIGN_HCENTER  = 0x0004;
constexpr int QT_ALIGN_VCENTER  = 0x0080;
constexpr int QT_ALIGN_CENTER   = QT_ALIGN_HCENTER | QT_ALIGN_VCENTER;
constexpr int QT_ECHO_NORMAL    = 0;
constexpr int QT_ECHO_PASSWORD  = 2;
constexpr int QT_IMAGE_FORMAT_RGB32 = 4;

class Qt6Bridge {
public:
	bool loaded = false;

	void *(*ucrt_malloc)(size_t) = nullptr;

	// Qt6Core
	void (*QString_fromUtf8)(Qt6ArrayData *ret, const char *str, int64_t size) = nullptr;
	void (*QString_dtor)(Qt6ArrayData *self) = nullptr;
	void (*QString_toUtf8)(const Qt6ArrayData *self, Qt6ArrayData *ret) = nullptr;
	void (*QByteArray_dtor)(Qt6ArrayData *self) = nullptr;
	void (*QObject_objectName)(const void *self, Qt6ArrayData *ret) = nullptr;
	void (*QObject_setObjectName)(void *self, const Qt6ArrayData *name) = nullptr;
	const Qt6ArrayData *(*QObject_children)(const void *self) = nullptr;
	void (*QObject_deleteLater)(void *self) = nullptr;
	int (*QMetaObject_indexOfSignal)(const void *mobj, const char *sig) = nullptr;
	void (*QMetaObject_method)(const void *mobj, Qt6MetaMethod *ret, int index) = nullptr;
	void (*QMetaObject_connectImpl)(
		Qt6Connection *ret,
		const void *sender, const Qt6MetaMethod *signal,
		const void *receiver, void **slot,
		Qt6SlotObjectBase *slotObj,
		int type) = nullptr;
	void (*QMetaObject_Connection_dtor)(Qt6Connection *self) = nullptr;

	// Qt6Gui
	void *(*QImage_ctor)(void *self, int w, int h, int format) = nullptr;
	uint8_t *(*QImage_bits)(void *self) = nullptr;
	void (*QImage_dtor)(void *self) = nullptr;
	void (*QPixmap_fromImage)(void *retPixmap, const void *qimage, int flags) = nullptr;
	void (*QPixmap_dtor)(void *self) = nullptr;

	// Qt6Widgets
	void *(*QWidget_ctor)(void *self, void *parent, int flags) = nullptr;
	void *(*QDialog_ctor)(void *self, void *parent, int flags) = nullptr;
	void *(*QGroupBox_ctor)(void *self, const Qt6ArrayData *title, void *parent) = nullptr;
	void *(*QLabel_ctor)(void *self, const Qt6ArrayData *text, void *parent, int flags) = nullptr;
	void *(*QLineEdit_ctor)(void *self, void *parent) = nullptr;
	void *(*QCheckBox_ctor)(void *self, const Qt6ArrayData *text, void *parent) = nullptr;
	bool (*QAbstractButton_isChecked)(void *self) = nullptr;
	void *(*QPushButton_ctor)(void *self, const Qt6ArrayData *text, void *parent) = nullptr;
	void *(*QComboBox_ctor)(void *self, void *parent) = nullptr;
	void *(*QListWidget_ctor)(void *self, void *parent) = nullptr;
	void *(*QVBoxLayout_ctor)(void *self, void *parent) = nullptr;
	void *(*QHBoxLayout_ctor)(void *self, void *parent) = nullptr;

	void (*QComboBox_clear)(void *self) = nullptr;
	int (*QComboBox_currentIndex)(const void *self) = nullptr;
	void (*QComboBox_setCurrentIndex)(void *self, int index) = nullptr;
	void (*QComboBox_insertItem)(void *self, int index, const Qt6ArrayData *text, const void *userData) = nullptr;

	void (*QListWidget_clear)(void *self) = nullptr;
	int (*QListWidget_currentRow)(const void *self) = nullptr;
	void (*QListWidget_setCurrentRow)(void *self, int row) = nullptr;
	void (*QListWidget_insertItem)(void *self, int row, const Qt6ArrayData *label) = nullptr;

	void (*QAbstractButton_setText)(void *self, const Qt6ArrayData *text) = nullptr;
	void (*QAbstractButton_setCheckable)(void *self, bool checkable) = nullptr;
	void (*QAbstractButton_setChecked)(void *self, bool checked) = nullptr;
	void (*QAbstractButton_click)(void *self) = nullptr;

	void (*QLabel_setText)(void *self, const Qt6ArrayData *text) = nullptr;
	void (*QLabel_setWordWrap)(void *self, bool on) = nullptr;
	void (*QLabel_setAlignment)(void *self, int align) = nullptr;
	void (*QLabel_setPixmap)(void *self, const void *pixmap) = nullptr;

	void (*QLineEdit_text)(const void *self, Qt6ArrayData *ret) = nullptr;
	void (*QLineEdit_setText)(void *self, const Qt6ArrayData *text) = nullptr;
	void (*QLineEdit_setReadOnly)(void *self, bool ro) = nullptr;
	void (*QLineEdit_setEchoMode)(void *self, int mode) = nullptr;
	void (*QLineEdit_setPlaceholderText)(void *self, const Qt6ArrayData *text) = nullptr;

	void (*QWidget_setEnabled)(void *self, bool enabled) = nullptr;
	bool (*QWidget_isVisible)(const void *self) = nullptr;
	void (*QWidget_setVisible)(void *self, bool visible) = nullptr;
	void (*QWidget_show)(void *self) = nullptr;
	void (*QWidget_hide)(void *self) = nullptr;
	void (*QWidget_raise)(void *self) = nullptr;
	void (*QWidget_activateWindow)(void *self) = nullptr;
	void (*QWidget_setWindowTitle)(void *self, const Qt6ArrayData *title) = nullptr;
	void (*QWidget_resize)(void *self, int w, int h) = nullptr;
	void (*QWidget_setFixedSize)(void *self, int w, int h) = nullptr;
	void (*QWidget_setMinimumHeight)(void *self, int h) = nullptr;
	void (*QWidget_setMinimumWidth)(void *self, int w) = nullptr;
	void (*QWidget_setStyleSheet)(void *self, const Qt6ArrayData *qss) = nullptr;
	void *(*QWidget_parentWidget)(const void *self) = nullptr;
	void *(*QWidget_layout)(const void *self) = nullptr;

	void (*QBoxLayout_insertWidget)(void *self, int index, void *widget, int stretch, int alignment) = nullptr;
	void (*QBoxLayout_addWidget)(void *self, void *widget, int stretch, int alignment) = nullptr;
	void (*QBoxLayout_addLayout)(void *self, void *layout, int stretch) = nullptr;
	void (*QBoxLayout_addStretch)(void *self, int stretch) = nullptr;
	void (*QBoxLayout_setSpacing)(void *self, int spacing) = nullptr;
	bool (*QLayout_activate)(void *self) = nullptr;
	void (*QLayout_setContentsMargins)(void *self, int l, int t, int r, int b) = nullptr;

	void *sym_staticMetaObject = nullptr;
	void *sym_comboMetaObject = nullptr;
	void *sym_lineEditMetaObject = nullptr;
	void *sym_listWidgetMetaObject = nullptr;

	bool Init() {
		if (loaded) return true;
		HMODULE hCore = GetModuleHandleA("Qt6Core.dll");
		HMODULE hGui  = GetModuleHandleA("Qt6Gui.dll");
		HMODULE hWidg = GetModuleHandleA("Qt6Widgets.dll");
		HMODULE hUcrt = GetModuleHandleA("ucrtbase.dll");
		if (!hCore || !hGui || !hWidg || !hUcrt) return false;

		*(FARPROC *)&ucrt_malloc = GetProcAddress(hUcrt, "malloc");
		if (!ucrt_malloc) return false;

		#define LOAD_C(field, sym) *(FARPROC *)&field = GetProcAddress(hCore, sym); if (!field) return false
		#define LOAD_G(field, sym) *(FARPROC *)&field = GetProcAddress(hGui, sym);  if (!field) return false
		#define LOAD_W(field, sym) *(FARPROC *)&field = GetProcAddress(hWidg, sym); if (!field) return false

		LOAD_C(QString_fromUtf8, "?fromUtf8@QString@@SA?AV1@PEBD_J@Z");
		LOAD_C(QString_dtor, "??1QString@@QEAA@XZ");
		LOAD_C(QString_toUtf8, "?toUtf8@QString@@QEGBA?AVQByteArray@@XZ");
		LOAD_C(QByteArray_dtor, "??1QByteArray@@QEAA@XZ");
		LOAD_C(QObject_objectName, "?objectName@QObject@@QEBA?AVQString@@XZ");
		LOAD_C(QObject_setObjectName, "?setObjectName@QObject@@QEAAXAEBVQString@@@Z");
		LOAD_C(QObject_children, "?children@QObject@@QEBAAEBV?$QList@PEAVQObject@@@@XZ");
		LOAD_C(QObject_deleteLater, "?deleteLater@QObject@@QEAAXXZ");
		LOAD_C(QMetaObject_indexOfSignal, "?indexOfSignal@QMetaObject@@QEBAHPEBD@Z");
		LOAD_C(QMetaObject_method, "?method@QMetaObject@@QEBA?AVQMetaMethod@@H@Z");
		LOAD_C(QMetaObject_connectImpl, "?connectImpl@QMetaObject@@CA?AVConnection@1@PEBVQObject@@AEBVQMetaMethod@@0PEAPEAXPEAVQSlotObjectBase@QtPrivate@@W4ConnectionType@Qt@@@Z");
		LOAD_C(QMetaObject_Connection_dtor, "??1Connection@QMetaObject@@QEAA@XZ");

		LOAD_G(QImage_ctor, "??0QImage@@QEAA@HHW4Format@0@@Z");
		LOAD_G(QImage_bits, "?bits@QImage@@QEAAPEAEXZ");
		LOAD_G(QImage_dtor, "??1QImage@@UEAA@XZ");
		LOAD_G(QPixmap_fromImage, "?fromImage@QPixmap@@SA?AV1@AEBVQImage@@V?$QFlags@W4ImageConversionFlag@Qt@@@@@Z");
		LOAD_G(QPixmap_dtor, "??1QPixmap@@UEAA@XZ");

		LOAD_W(QWidget_ctor, "??0QWidget@@QEAA@PEAV0@V?$QFlags@W4WindowType@Qt@@@@@Z");
		LOAD_W(QDialog_ctor, "??0QDialog@@QEAA@PEAVQWidget@@V?$QFlags@W4WindowType@Qt@@@@@Z");
		LOAD_W(QGroupBox_ctor, "??0QGroupBox@@QEAA@AEBVQString@@PEAVQWidget@@@Z");
		LOAD_W(QLabel_ctor, "??0QLabel@@QEAA@AEBVQString@@PEAVQWidget@@V?$QFlags@W4WindowType@Qt@@@@@Z");
		LOAD_W(QLineEdit_ctor, "??0QLineEdit@@QEAA@PEAVQWidget@@@Z");
		LOAD_W(QCheckBox_ctor, "??0QCheckBox@@QEAA@AEBVQString@@PEAVQWidget@@@Z");
		LOAD_W(QAbstractButton_isChecked, "?isChecked@QAbstractButton@@QEBA_NXZ");
		LOAD_W(QPushButton_ctor, "??0QPushButton@@QEAA@AEBVQString@@PEAVQWidget@@@Z");
		LOAD_W(QComboBox_ctor, "??0QComboBox@@QEAA@PEAVQWidget@@@Z");
		LOAD_W(QListWidget_ctor, "??0QListWidget@@QEAA@PEAVQWidget@@@Z");
		LOAD_W(QVBoxLayout_ctor, "??0QVBoxLayout@@QEAA@PEAVQWidget@@@Z");
		LOAD_W(QHBoxLayout_ctor, "??0QHBoxLayout@@QEAA@PEAVQWidget@@@Z");

		LOAD_W(QComboBox_clear, "?clear@QComboBox@@QEAAXXZ");
		LOAD_W(QComboBox_currentIndex, "?currentIndex@QComboBox@@QEBAHXZ");
		LOAD_W(QComboBox_setCurrentIndex, "?setCurrentIndex@QComboBox@@QEAAXH@Z");
		LOAD_W(QComboBox_insertItem, "?insertItem@QComboBox@@QEAAXHAEBVQString@@AEBVQVariant@@@Z");

		LOAD_W(QListWidget_clear, "?clear@QListWidget@@QEAAXXZ");
		LOAD_W(QListWidget_currentRow, "?currentRow@QListWidget@@QEBAHXZ");
		LOAD_W(QListWidget_setCurrentRow, "?setCurrentRow@QListWidget@@QEAAXH@Z");
		LOAD_W(QListWidget_insertItem, "?insertItem@QListWidget@@QEAAXHAEBVQString@@@Z");

		LOAD_W(QAbstractButton_setText, "?setText@QAbstractButton@@QEAAXAEBVQString@@@Z");
		LOAD_W(QAbstractButton_setCheckable, "?setCheckable@QAbstractButton@@QEAAX_N@Z");
		LOAD_W(QAbstractButton_setChecked, "?setChecked@QAbstractButton@@QEAAX_N@Z");
		LOAD_W(QAbstractButton_click, "?click@QAbstractButton@@QEAAXXZ");

		LOAD_W(QLabel_setText, "?setText@QLabel@@QEAAXAEBVQString@@@Z");
		LOAD_W(QLabel_setWordWrap, "?setWordWrap@QLabel@@QEAAX_N@Z");
		LOAD_W(QLabel_setAlignment, "?setAlignment@QLabel@@QEAAXV?$QFlags@W4AlignmentFlag@Qt@@@@@Z");
		LOAD_W(QLabel_setPixmap, "?setPixmap@QLabel@@QEAAXAEBVQPixmap@@@Z");

		LOAD_W(QLineEdit_text, "?text@QLineEdit@@QEBA?AVQString@@XZ");
		LOAD_W(QLineEdit_setText, "?setText@QLineEdit@@QEAAXAEBVQString@@@Z");
		LOAD_W(QLineEdit_setReadOnly, "?setReadOnly@QLineEdit@@QEAAX_N@Z");
		LOAD_W(QLineEdit_setEchoMode, "?setEchoMode@QLineEdit@@QEAAXW4EchoMode@1@@Z");
		LOAD_W(QLineEdit_setPlaceholderText, "?setPlaceholderText@QLineEdit@@QEAAXAEBVQString@@@Z");

		LOAD_W(QWidget_setEnabled, "?setEnabled@QWidget@@QEAAX_N@Z");
		LOAD_W(QWidget_isVisible, "?isVisible@QWidget@@QEBA_NXZ");
		LOAD_W(QWidget_setVisible, "?setVisible@QWidget@@UEAAX_N@Z");
		LOAD_W(QWidget_show, "?show@QWidget@@QEAAXXZ");
		LOAD_W(QWidget_hide, "?hide@QWidget@@QEAAXXZ");
		LOAD_W(QWidget_raise, "?raise@QWidget@@QEAAXXZ");
		LOAD_W(QWidget_activateWindow, "?activateWindow@QWidget@@QEAAXXZ");
		LOAD_W(QWidget_setWindowTitle, "?setWindowTitle@QWidget@@QEAAXAEBVQString@@@Z");
		LOAD_W(QWidget_resize, "?resize@QWidget@@QEAAXHH@Z");
		LOAD_W(QWidget_setFixedSize, "?setFixedSize@QWidget@@QEAAXHH@Z");
		LOAD_W(QWidget_setMinimumHeight, "?setMinimumHeight@QWidget@@QEAAXH@Z");
		LOAD_W(QWidget_setMinimumWidth, "?setMinimumWidth@QWidget@@QEAAXH@Z");
		LOAD_W(QWidget_setStyleSheet, "?setStyleSheet@QWidget@@QEAAXAEBVQString@@@Z");
		LOAD_W(QWidget_parentWidget, "?parentWidget@QWidget@@QEBAPEAV1@XZ");
		LOAD_W(QWidget_layout, "?layout@QWidget@@QEBAPEAVQLayout@@XZ");

		LOAD_W(QBoxLayout_insertWidget, "?insertWidget@QBoxLayout@@QEAAXHPEAVQWidget@@HV?$QFlags@W4AlignmentFlag@Qt@@@@@Z");
		LOAD_W(QBoxLayout_addWidget, "?addWidget@QBoxLayout@@QEAAXPEAVQWidget@@HV?$QFlags@W4AlignmentFlag@Qt@@@@@Z");
		LOAD_W(QBoxLayout_addLayout, "?addLayout@QBoxLayout@@QEAAXPEAVQLayout@@H@Z");
		LOAD_W(QBoxLayout_addStretch, "?addStretch@QBoxLayout@@QEAAXH@Z");
		LOAD_W(QBoxLayout_setSpacing, "?setSpacing@QBoxLayout@@UEAAXH@Z");
		LOAD_W(QLayout_activate, "?activate@QLayout@@QEAA_NXZ");
		LOAD_W(QLayout_setContentsMargins, "?setContentsMargins@QLayout@@QEAAXHHHH@Z");

		sym_staticMetaObject = (void *)GetProcAddress(hWidg, "?staticMetaObject@QAbstractButton@@2UQMetaObject@@B");
		sym_comboMetaObject = (void *)GetProcAddress(hWidg, "?staticMetaObject@QComboBox@@2UQMetaObject@@B");
		sym_lineEditMetaObject = (void *)GetProcAddress(hWidg, "?staticMetaObject@QLineEdit@@2UQMetaObject@@B");
		sym_listWidgetMetaObject = (void *)GetProcAddress(hWidg, "?staticMetaObject@QListWidget@@2UQMetaObject@@B");
		if (!sym_staticMetaObject || !sym_comboMetaObject || !sym_lineEditMetaObject || !sym_listWidgetMetaObject) return false;

		#undef LOAD_C
		#undef LOAD_G
		#undef LOAD_W
		loaded = true;
		return true;
	}

	// Helpers
	void *AllocObj(size_t bytes = 80) const {
		void *m = ucrt_malloc(bytes);
		if (m) memset(m, 0, bytes);
		return m;
	}

	std::string QStringToStd(const Qt6ArrayData &qstr) const {
		Qt6ArrayData qba = {nullptr, nullptr, 0};
		QString_toUtf8(&qstr, &qba);
		std::string res;
		if (qba.ptr && qba.size > 0) res.assign((const char *)qba.ptr, (size_t)qba.size);
		QByteArray_dtor(&qba);
		return res;
	}

	std::string GetObjectName(const void *obj) const {
		if (!loaded || !obj) return "";
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QObject_objectName(obj, &qstr);
		std::string res = QStringToStd(qstr);
		QString_dtor(&qstr);
		return res;
	}

	void *FindChildByName(void *root, const char *targetName, int depth = 0) const {
		if (!loaded || !root || depth > 12) return nullptr;
		if (GetObjectName(root) == targetName) return root;
		const Qt6ArrayData *kids = QObject_children(root);
		if (!kids || !kids->ptr || kids->size <= 0) return nullptr;
		void **arr = (void **)kids->ptr;
		for (int64_t i = 0; i < kids->size; ++i) {
			if (void *found = FindChildByName(arr[i], targetName, depth + 1)) return found;
		}
		return nullptr;
	}

	void *CreateWidget(void *parent = nullptr) const {
		void *m = AllocObj();
		if (m) QWidget_ctor(m, parent, 0);
		return m;
	}

	void *CreateQDialog(void *parent = nullptr) const {
		void *m = AllocObj();
		if (m) QDialog_ctor(m, parent, 0);
		return m;
	}

	void *CreateGroupBox(const char *utf8Title, void *parent = nullptr) const {
		void *m = AllocObj();
		if (!m) return nullptr;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Title, (int64_t)strlen(utf8Title));
		QGroupBox_ctor(m, &qstr, parent);
		QString_dtor(&qstr);
		return m;
	}

	void *CreateLabel(const char *utf8Text, void *parent = nullptr) const {
		void *m = AllocObj();
		if (!m) return nullptr;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		QLabel_ctor(m, &qstr, parent, 0);
		QString_dtor(&qstr);
		return m;
	}

	void *CreateLineEdit(void *parent = nullptr) const {
		void *m = AllocObj();
		if (m) QLineEdit_ctor(m, parent);
		return m;
	}

	void *CreateCheckBox(const char *utf8Text, void *parent = nullptr) const {
		void *m = AllocObj();
		if (!m) return nullptr;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		QCheckBox_ctor(m, &qstr, parent);
		QString_dtor(&qstr);
		return m;
	}

	void *CreatePushButton(const char *utf8Text, void *parent = nullptr) const {
		void *m = AllocObj();
		if (!m) return nullptr;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		QPushButton_ctor(m, &qstr, parent);
		QString_dtor(&qstr);
		return m;
	}

	void *CreateComboBox(void *parent = nullptr) const {
		void *m = AllocObj();
		if (m) QComboBox_ctor(m, parent);
		return m;
	}

	void *CreateListWidget(void *parent = nullptr) const {
		void *m = AllocObj();
		if (m) QListWidget_ctor(m, parent);
		return m;
	}

	void ComboBoxInsertItem(void *combo, int index, const char *utf8Text) const {
		if (!loaded || !combo) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		alignas(8) uint8_t emptyVariant[32] = {0};
		QComboBox_insertItem(combo, index, &qstr, emptyVariant);
		QString_dtor(&qstr);
	}

	void ListWidgetInsertItem(void *list, int row, const char *utf8Text) const {
		if (!loaded || !list) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		QListWidget_insertItem(list, row, &qstr);
		QString_dtor(&qstr);
	}

	void *CreateVBoxLayout(void *parent = nullptr) const {
		void *m = AllocObj();
		if (m) QVBoxLayout_ctor(m, parent);
		return m;
	}

	void *CreateHBoxLayout(void *parent = nullptr) const {
		void *m = AllocObj();
		if (m) QHBoxLayout_ctor(m, parent);
		return m;
	}

	void SetObjectName(void *obj, const char *utf8Name) const {
		if (!loaded || !obj) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Name, (int64_t)strlen(utf8Name));
		QObject_setObjectName(obj, &qstr);
		QString_dtor(&qstr);
	}

	void SetWindowTitle(void *w, const char *utf8Title) const {
		if (!loaded || !w) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Title, (int64_t)strlen(utf8Title));
		QWidget_setWindowTitle(w, &qstr);
		QString_dtor(&qstr);
	}

	void SetStyleSheet(void *w, const char *utf8Qss) const {
		if (!loaded || !w) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Qss, (int64_t)strlen(utf8Qss));
		QWidget_setStyleSheet(w, &qstr);
		QString_dtor(&qstr);
	}

	void SetButtonText(void *btn, const char *utf8Text) const {
		if (!loaded || !btn) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		QAbstractButton_setText(btn, &qstr);
		QString_dtor(&qstr);
	}

	void SetLabelText(void *lbl, const char *utf8Text) const {
		if (!loaded || !lbl) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		QLabel_setText(lbl, &qstr);
		QString_dtor(&qstr);
	}

	void SetLineEditText(void *ed, const char *utf8Text) const {
		if (!loaded || !ed) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		QLineEdit_setText(ed, &qstr);
		QString_dtor(&qstr);
	}

	void SetLineEditPlaceholder(void *ed, const char *utf8Text) const {
		if (!loaded || !ed) return;
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QString_fromUtf8(&qstr, utf8Text, (int64_t)strlen(utf8Text));
		QLineEdit_setPlaceholderText(ed, &qstr);
		QString_dtor(&qstr);
	}

	std::string GetLineEditText(const void *ed) const {
		if (!loaded || !ed) return "";
		Qt6ArrayData qstr = {nullptr, nullptr, 0};
		QLineEdit_text(ed, &qstr);
		std::string res = QStringToStd(qstr);
		QString_dtor(&qstr);
		return res;
	}

	template<class Paint>
	bool SetLabelRgb32Image(void *lbl, int w, int h, Paint paint) const {
		if (!loaded || !lbl || w <= 0 || h <= 0) return false;
		alignas(16) uint8_t qimgBuf[64] = {0};
		alignas(16) uint8_t qpixBuf[64] = {0};
		// Paint directly into Qt-owned storage so repaints remain safe.
		QImage_ctor(qimgBuf, w, h, QT_IMAGE_FORMAT_RGB32);
		auto *owned = QImage_bits(qimgBuf);
		if (!owned) {
			QImage_dtor(qimgBuf);
			return false;
		}
		paint(reinterpret_cast<uint32_t *>(owned));
		QPixmap_fromImage(qpixBuf, qimgBuf, 0);
		QLabel_setPixmap(lbl, qpixBuf);
		QPixmap_dtor(qpixBuf);
		QImage_dtor(qimgBuf);
		return true;
	}

	bool ConnectSignal(void *sender, void *metaObj, const char *sigName, void (*cb)(void *), void *userData) const {
		if (!loaded || !sender || !metaObj) return false;
		int sigIdx = QMetaObject_indexOfSignal(metaObj, sigName);
		if (sigIdx < 0) return false;
		Qt6MetaMethod mm = {nullptr, 0};
		QMetaObject_method(metaObj, &mm, sigIdx);

		void *slotPtr = nullptr;
		auto *slotObj = new Qt6ClickSlot(cb, userData);
		Qt6Connection conn = {nullptr};
		QMetaObject_connectImpl(&conn, sender, &mm, sender, &slotPtr, slotObj, 0);
		bool ok = (conn.d_ptr != nullptr);
		QMetaObject_Connection_dtor(&conn);
		return ok;
	}

	bool ConnectButtonClicked(void *btn, void (*cb)(void *), void *userData) const {
		return ConnectSignal(btn, sym_staticMetaObject, "clicked(bool)", cb, userData);
	}
};
