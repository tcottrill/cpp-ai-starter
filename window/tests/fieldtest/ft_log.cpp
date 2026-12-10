// ft_log.cpp - see ft_log.h.
#include "ft_log.h"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

long long MonoNs()
{
	timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return static_cast<long long>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

long long g_startNsForCrash = 0;   // read by the crash handler
int       g_fdForCrash = -1;

void WriteAll(int fd, const char* data, size_t len)
{
	while (len > 0) {
		const ssize_t n = ::write(fd, data, len);
		if (n < 0) {
			if (errno == EINTR) continue;
			return;
		}
		data += n;
		len -= static_cast<size_t>(n);
	}
}

bool MakeDirs(const std::string& path)
{
	if (path.empty()) return false;
	std::string cur;
	for (size_t i = 0; i <= path.size(); ++i) {
		if (i == path.size() || path[i] == '/') {
			if (!cur.empty() && cur != "/")
				if (mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) return false;
		}
		if (i < path.size()) cur += path[i];
	}
	struct stat st;
	return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

} // namespace

std::string FtWallStamp()
{
	const time_t t = time(nullptr);
	tm lt;
	localtime_r(&t, &lt);
	char buf[32];
	std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &lt);
	return buf;
}

FtLog& FtLog::Get()
{
	static FtLog log;
	return log;
}

void FtLog::Start()
{
	m_startNs = MonoNs();
	g_startNsForCrash = m_startNs;
}

double FtLog::Now() const
{
	return static_cast<double>(MonoNs() - m_startNs) / 1e9;
}

void FtLog::Emit(const std::string& line)
{
	WriteAll(2, line.data(), line.size());
	if (m_fd >= 0) WriteAll(m_fd, line.data(), line.size());
	else m_pending.push_back(line);
}

void FtLog::LineStr(const char* tag, const std::string& text)
{
	const double t = Now();
	std::lock_guard<std::mutex> lock(m_mutex);
	size_t pos = 0;
	do {
		const size_t nl = text.find('\n', pos);
		const std::string part = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
		char head[48];
		std::snprintf(head, sizeof head, "[%9.3f] [%s] ", t, tag);
		Emit(std::string(head) + part + "\n");
		if (nl == std::string::npos) break;
		pos = nl + 1;
	} while (pos <= text.size());
}

void FtLog::Line(const char* tag, const char* fmt, ...)
{
	char stackBuf[1024];
	va_list ap;
	va_start(ap, fmt);
	va_list ap2;
	va_copy(ap2, ap);
	const int n = std::vsnprintf(stackBuf, sizeof stackBuf, fmt, ap);
	va_end(ap);
	if (n >= 0 && static_cast<size_t>(n) < sizeof stackBuf) {
		va_end(ap2);
		LineStr(tag, std::string(stackBuf, static_cast<size_t>(n)));
		return;
	}
	std::string big(static_cast<size_t>(n > 0 ? n : 0) + 1, '\0');
	std::vsnprintf(&big[0], big.size(), fmt, ap2);
	va_end(ap2);
	big.resize(static_cast<size_t>(n > 0 ? n : 0));
	LineStr(tag, big);
}

void FtLog::RememberModuleLine(const std::string& s)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (m_moduleLines.size() < 40) m_moduleLines.push_back(s);
}

bool FtLog::Open(const std::string& dirOverride, const std::string& backend, const std::string& mode)
{
	std::vector<std::string> candidates;
	std::vector<std::string> names;
	if (!dirOverride.empty()) {
		candidates.push_back(dirOverride); names.push_back("--log-dir");
	} else {
		if (const char* home = std::getenv("HOME")) {
			if (*home) { candidates.push_back(std::string(home) + "/WindowFieldTest"); names.push_back("$HOME/WindowFieldTest"); }
		}
		if (const char* st = std::getenv("XDG_STATE_HOME")) {
			if (*st) { candidates.push_back(std::string(st) + "/WindowFieldTest"); names.push_back("$XDG_STATE_HOME/WindowFieldTest"); }
		}
		candidates.push_back("/tmp"); names.push_back("/tmp");
	}
	const std::string file = "fieldtest-" + backend + "-" + mode + "-" + FtWallStamp() + ".log";
	std::string notes;
	for (size_t i = 0; i < candidates.size(); ++i) {
		if (!MakeDirs(candidates[i])) {
			notes += "directory " + candidates[i] + " (" + names[i] + ") could not be created: " + std::strerror(errno) + "\n";
			continue;
		}
		const std::string path = candidates[i] + "/" + file;
		const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
		if (fd < 0) {
			notes += "file " + path + " could not be opened: " + std::strerror(errno) + "\n";
			continue;
		}
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_fd = fd;
			g_fdForCrash = fd;
			m_path = path;
			m_dir = candidates[i];
			for (const std::string& l : m_pending) WriteAll(fd, l.data(), l.size());
			m_pending.clear();
		}
		if (!notes.empty()) {
			while (!notes.empty() && notes.back() == '\n') notes.pop_back();
			Line("log", "earlier directories failed: %s", notes.c_str());
		}
		Line("log", "log directory is %s (%s)", m_dir.c_str(), names[i].c_str());
		Line("log", "log file is %s", m_path.c_str());
		return true;
	}
	Line("log", "NO LOG FILE could be created; the log goes to stderr only. %s", notes.c_str());
	return false;
}

void FtLog::CrashLine(const char* msg)
{
	// No allocation, no stdio, no locks: digits by hand.
	char buf[256];
	size_t n = 0;
	long long ns = MonoNs() - g_startNsForCrash;
	if (ns < 0) ns = 0;
	long long ms = ns / 1000000LL;
	const long long sec = ms / 1000;
	ms %= 1000;
	buf[n++] = '[';
	char digits[24];
	int d = 0;
	long long v = sec;
	do { digits[d++] = static_cast<char>('0' + v % 10); v /= 10; } while (v > 0 && d < 20);
	for (int pad = d; pad < 5; ++pad) buf[n++] = ' ';
	while (d > 0) buf[n++] = digits[--d];
	buf[n++] = '.';
	buf[n++] = static_cast<char>('0' + ms / 100);
	buf[n++] = static_cast<char>('0' + (ms / 10) % 10);
	buf[n++] = static_cast<char>('0' + ms % 10);
	const char* tag = "] [crash] ";
	while (*tag && n < sizeof buf - 2) buf[n++] = *tag++;
	while (*msg && n < sizeof buf - 2) buf[n++] = *msg++;
	buf[n++] = '\n';
	WriteAll(2, buf, n);
	if (g_fdForCrash >= 0) WriteAll(g_fdForCrash, buf, n);
}
