#include "content.h"
#include "charset.h"
#include "url.h"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string lowerAscii(std::string value) {
	for (char &c : value) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return value;
}

std::string trimWhitespace(const std::string &value) {
	size_t start = 0;
	while (start < value.size() &&
	       (value[start] == ' ' || value[start] == '\t' || value[start] == '\r')) {
		++start;
	}
	size_t end = value.size();
	while (end > start &&
	       (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r')) {
		--end;
	}
	return value.substr(start, end - start);
}

std::vector<std::string> splitLines(const std::string &body) {
	std::vector<std::string> lines;
	size_t start = 0;
	while (start <= body.size()) {
		size_t end = body.find('\n', start);
		if (end == std::string::npos) {
			if (start < body.size()) {
				lines.push_back(body.substr(start));
			}
			break;
		}
		std::string line = body.substr(start, end - start);
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		lines.push_back(std::move(line));
		start = end + 1;
	}
	return lines;
}

std::string baseMimeType(const std::string &content_type) {
	std::string value = content_type;
	size_t semicolon = value.find(';');
	if (semicolon != std::string::npos) {
		value.resize(semicolon);
	}
	return lowerAscii(trimWhitespace(value));
}

std::string urlPathForInference(const std::string &url) {
	std::string clean = url;
	size_t fragment = clean.find('#');
	if (fragment != std::string::npos) {
		clean.resize(fragment);
	}
	size_t query = clean.find('?');
	if (query != std::string::npos) {
		clean.resize(query);
	}
	size_t scheme = clean.find("://");
	size_t search = scheme == std::string::npos ? 0 : scheme + 3;
	size_t slash = clean.find('/', search);
	return slash == std::string::npos ? std::string() : clean.substr(slash);
}

std::string inferMimeFromPath(const std::string &url) {
	std::string path = lowerAscii(urlPathForInference(url));
	size_t dot = path.rfind('.');
	if (dot == std::string::npos) {
		return {};
	}
	std::string extension = path.substr(dot);
	if (extension == ".html" || extension == ".htm" || extension == ".xhtml") {
		return "text/html";
	}
	if (extension == ".gmi" || extension == ".gemini") {
		return "text/gemini";
	}
	if (extension == ".txt" || extension == ".md" || extension == ".log" ||
	    extension == ".csv" || extension == ".json" || extension == ".xml" ||
	    extension == ".css" || extension == ".js") {
		return "text/plain";
	}
	if (extension == ".png") {
		return "image/png";
	}
	if (extension == ".jpg" || extension == ".jpeg") {
		return "image/jpeg";
	}
	if (extension == ".gif") {
		return "image/gif";
	}
	if (extension == ".webp") {
		return "image/webp";
	}
	if (extension == ".svg") {
		return "text/plain";
	}
	if (extension == ".pdf") {
		return "application/pdf";
	}
	if (extension == ".zip") {
		return "application/zip";
	}
	if (extension == ".gz" || extension == ".tgz") {
		return "application/gzip";
	}
	if (extension == ".xz" || extension == ".bz2" || extension == ".zst") {
		return "application/octet-stream";
	}
	if (extension == ".tar") {
		return "application/x-tar";
	}
	if (extension == ".mp3" || extension == ".ogg" || extension == ".wav" ||
	    extension == ".flac" || extension == ".opus") {
		return "audio/octet-stream";
	}
	if (extension == ".mp4" || extension == ".webm" || extension == ".mkv" ||
	    extension == ".avi") {
		return "video/octet-stream";
	}
	if (extension == ".exe" || extension == ".dll" || extension == ".so" ||
	    extension == ".bin" || extension == ".o" || extension == ".a") {
		return "application/octet-stream";
	}
	return {};
}

bool bodyHasNul(const std::string &body) {
	return body.find('\0') != std::string::npos;
}

bool isKnownTextMime(const std::string &mime) {
	return mime.rfind("text/", 0) == 0 ||
	       mime == "application/json" || mime == "application/xml" ||
	       mime == "application/xhtml+xml" || mime == "application/javascript";
}

bool isBinaryMime(const std::string &mime) {
	if (mime.empty() || isKnownTextMime(mime) || mime == "application/x-gopher") {
		return false;
	}
	auto endsWith = [&mime](const std::string &suffix) {
		return mime.size() >= suffix.size() &&
		       mime.compare(mime.size() - suffix.size(), suffix.size(), suffix) == 0;
	};
	if (endsWith("+json") || endsWith("+xml")) {
		return false;
	}
	return mime.rfind("image/", 0) == 0 || mime.rfind("audio/", 0) == 0 ||
	       mime.rfind("video/", 0) == 0 || mime.rfind("font/", 0) == 0 ||
	       mime.rfind("application/", 0) == 0;
}

std::string renderPreformatted(const std::string &body) {
	return "<pre>" + html_escape(body) + "</pre>";
}

std::string renderPlainText(const std::string &body) {
	std::string content = body;
	if (content.empty() || content.back() != '\n') {
		content.push_back('\n');
	}
	return renderPreformatted(content);
}

std::string renderBinaryPlaceholder(const std::string &mime) {
	std::string shown = mime.empty() ? "unknown media type" : mime;
	return "<h1>Unsupported content</h1><p>Binary content (" +
	       html_escape(shown) +
	       "). Press d to download this page.</p>";
}

std::string renderGemtext(const std::string &body, bool spartan) {
	std::string html = "<pre>";
	bool preformatted = false;
	for (const std::string &raw_line : splitLines(body)) {
		std::string line = raw_line;
		if (line.rfind("```", 0) == 0) {
			preformatted = !preformatted;
			continue;
		}
		if (preformatted) {
			html += html_escape(line);
			html += '\n';
			continue;
		}
		bool link_line = line.rfind("=>", 0) == 0 ||
		                 (spartan && line.rfind("=:", 0) == 0);
		if (link_line) {
			size_t pos = 2;
			while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
				++pos;
			}
			size_t url_start = pos;
			while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') {
				++pos;
			}
			std::string target = line.substr(url_start, pos - url_start);
			std::string label = trimWhitespace(line.substr(pos));
			if (target.empty()) {
				html += html_escape(line);
				html += '\n';
				continue;
			}
			if (label.empty()) {
				label = target;
			}
			html += "<a href=\"" + html_escape(target) + "\">" +
			        html_escape(label) + "</a>\n";
			continue;
		}
		if (!line.empty() && line[0] == '#') {
			size_t hashes = 0;
			while (hashes < line.size() && hashes < 3 && line[hashes] == '#') {
				++hashes;
			}
			if (hashes > 0 &&
			    (hashes == line.size() || line[hashes] == ' ' || line[hashes] == '\t')) {
				std::string heading = trimWhitespace(line.substr(hashes));
				html += html_escape(heading);
				html += '\n';
				continue;
			}
		}
		if (line.rfind("* ", 0) == 0) {
			html += "\xE2\x80\xA2 ";
			html += html_escape(line.substr(2));
			html += '\n';
			continue;
		}
		html += html_escape(line);
		html += '\n';
	}
	html += "</pre>";
	return html;
}

std::vector<std::string> splitTabs(const std::string &line) {
	std::vector<std::string> fields;
	size_t start = 0;
	while (true) {
		size_t tab = line.find('\t', start);
		if (tab == std::string::npos) {
			fields.push_back(line.substr(start));
			break;
		}
		fields.push_back(line.substr(start, tab - start));
		start = tab + 1;
	}
	return fields;
}

bool looksLikeGopherMenu(const std::string &body) {
	for (const std::string &line : splitLines(body)) {
		if (line == ".") {
			continue;
		}
		std::vector<std::string> fields = splitTabs(line);
		if (fields.size() >= 4 && !fields[0].empty() && !fields[2].empty() &&
		    !fields[3].empty() &&
		    std::all_of(fields[3].begin(), fields[3].end(),
		                [](unsigned char c) { return std::isdigit(c) != 0; })) {
			return true;
		}
	}
	return false;
}

std::string gopherItemType(const std::string &url) {
	if (url_scheme(url) != "gopher") {
		return {};
	}
	size_t scheme = url.find("://");
	if (scheme == std::string::npos) {
		return {};
	}
	size_t path = url.find('/', scheme + 3);
	if (path == std::string::npos || path + 1 >= url.size()) {
		return "1";
	}
	return url.substr(path + 1, 1);
}

std::string gopherUrl(const std::string &host, const std::string &port,
                      char type, const std::string &selector) {
	std::string url = "gopher://";
	if (host.find(':') != std::string::npos && host.front() != '[') {
		url += "[" + host + "]";
	} else {
		url += host;
	}
	if (!port.empty() && port != "70") {
		url += ":" + port;
	}
	url.push_back('/');
	url.push_back(type);
	url += url_encode_component(selector, true);
	return url;
}

std::string renderGopherMenu(const std::string &body) {
	std::string html = "<pre>";
	for (const std::string &line : splitLines(body)) {
		if (line == ".") {
			break;
		}
		std::vector<std::string> fields = splitTabs(line);
		if (fields.size() < 4 || fields[0].empty()) {
			html += html_escape(line);
			html += '\n';
			continue;
		}
		char type = fields[0][0];
		std::string display = fields[0].substr(1);
		if (display.empty()) {
			display = fields[1].empty() ? fields[2] : fields[1];
		}
		bool informational = type == 'i' || type == '3';
		if (informational || fields[2].empty()) {
			html += html_escape(display);
			html += '\n';
			continue;
		}
		std::string target = gopherUrl(fields[2], fields[3], type, fields[1]);
		html += "<a href=\"" + html_escape(target) + "\">" +
		        html_escape(display) + "</a>\n";
	}
	html += "</pre>";
	return html;
}

std::string directoryUrl(const std::string &url) {
	std::string clean = url;
	size_t fragment = clean.find('#');
	if (fragment != std::string::npos) {
		clean.resize(fragment);
	}
	size_t query = clean.find('?');
	if (query != std::string::npos) {
		clean.resize(query);
	}
	size_t scheme = clean.find("://");
	if (scheme == std::string::npos) {
		return clean;
	}
	size_t path = clean.find('/', scheme + 3);
	if (path == std::string::npos) {
		return clean + "/";
	}
	if (clean.back() != '/') {
		clean.push_back('/');
	}
	return clean;
}

struct FtpParsedEntry {
	std::string name;
	bool directory = false;
	std::string detail;
};

std::vector<FtpParsedEntry> parseFtpListing(const std::string &body) {
	std::vector<FtpParsedEntry> entries;
	for (const std::string &line : splitLines(body)) {
		if (line.empty() || line.back() == '\r') {
			continue;
		}
		if (line.rfind("total ", 0) == 0) {
			continue;
		}
		if (line.size() >= 10 &&
		    (line[0] == 'd' || line[0] == '-' || line[0] == 'l' ||
		     line[0] == 'b' || line[0] == 'c' || line[0] == 'p' || line[0] == 's')) {
			size_t pos = 0;
			std::vector<std::string> tokens;
			while (tokens.size() < 8 && pos < line.size()) {
				while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
					++pos;
				}
				size_t start = pos;
				while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') {
					++pos;
				}
				if (pos > start) {
					tokens.push_back(line.substr(start, pos - start));
				}
			}
			if (tokens.size() == 8) {
				while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
					++pos;
				}
				std::string name = line.substr(pos);
				while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) {
					name.pop_back();
				}
				if (name == "." || name == ".." || name.empty()) {
					continue;
				}
				FtpParsedEntry entry;
				entry.directory = tokens[0][0] == 'd';
				entry.detail = tokens[4];
				size_t arrow = name.find(" -> ");
				if (tokens[0][0] == 'l' && arrow != std::string::npos) {
					name.resize(arrow);
				}
				entry.name = name;
				entries.push_back(std::move(entry));
			}
			continue;
		}
		// Common DOS/Windows FTP listing:
		// 12-29-26  12:00PM       <DIR>          dirname
		// 12-29-26  12:00PM                 1234 file.txt
		size_t dir_marker = line.find("<DIR>");
		if (dir_marker != std::string::npos) {
			std::string name = trimWhitespace(line.substr(dir_marker + 5));
			if (!name.empty() && name != "." && name != "..") {
				entries.push_back({name, true, ""});
			}
			continue;
		}
		if (line.size() > 5 && std::isdigit(static_cast<unsigned char>(line[0])) &&
		    line[2] == '-' && (line[5] == '-' || line[5] == '/')) {
			size_t pos = 0;
			std::vector<std::string> tokens;
			while (tokens.size() < 3 && pos < line.size()) {
				while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
					++pos;
				}
				size_t start = pos;
				while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') {
					++pos;
				}
				if (pos > start) {
					tokens.push_back(line.substr(start, pos - start));
				}
			}
			if (tokens.size() == 3) {
				std::string name = trimWhitespace(line.substr(pos));
				if (!name.empty() && name != "." && name != "..") {
					entries.push_back({name, false, tokens[2]});
				}
			}
		}
	}
	return entries;
}

std::string renderFtpListing(const std::string &body, const std::string &url) {
	std::vector<FtpParsedEntry> parsed = parseFtpListing(body);
	if (parsed.empty()) {
		return {};
	}
	std::string base = directoryUrl(url);
	std::vector<ListingEntry> entries;
	entries.push_back({"..", "../", true, ""});
	for (const FtpParsedEntry &entry : parsed) {
		ListingEntry listed;
		listed.name = entry.name;
		listed.directory = entry.directory;
		listed.detail = entry.detail;
		std::string href = url_encode_component(entry.name) +
		                   (entry.directory ? "/" : "");
		listed.href = resolve_url(base, href);
		entries.push_back(std::move(listed));
	}
	return directory_listing_html("FTP directory", entries);
}

Document parseGeneratedHtml(const std::string &html) {
	return parse_document(html.data(), html.size());
}

} // namespace

std::string html_escape(const std::string &text) {
	std::string escaped;
	escaped.reserve(text.size() + text.size() / 8);
	for (char c : text) {
		switch (c) {
		case '&':
			escaped += "&amp;";
			break;
		case '<':
			escaped += "&lt;";
			break;
		case '>':
			escaped += "&gt;";
			break;
		case '"':
			escaped += "&quot;";
			break;
		case '\'':
			escaped += "&#39;";
			break;
		default:
			escaped.push_back(c);
			break;
		}
	}
	return escaped;
}

std::string directory_listing_html(const std::string &title,
                                   const std::vector<ListingEntry> &entries) {
	std::string html = "<h1>" + html_escape(title) + "</h1><pre>";
	for (const ListingEntry &entry : entries) {
		std::string shown = entry.name;
		if (entry.directory && shown != ".." &&
		    (shown.empty() || shown.back() != '/')) {
			shown.push_back('/');
		}
		html += "<a href=\"" + html_escape(entry.href) + "\">" +
		        html_escape(shown) + "</a>";
		if (!entry.detail.empty()) {
			html += "  (" + html_escape(entry.detail) + ")";
		}
		html += '\n';
	}
	html += "</pre>";
	return html;
}

Document document_from_response(const std::string &raw_body,
                                const std::string &content_type,
                                const std::string &url,
                                const ContentOptions &options) {
	std::string scheme = url_scheme(url);
	std::string mime = baseMimeType(content_type);
	std::string decoded_body = raw_body;
	// Binary bodies with NUL bytes are left untouched.
	if (!isBinaryMime(mime) && raw_body.find('\0') == std::string::npos) {
		decoded_body = decode_response_body(raw_body, content_type);
	}
	const std::string &body = decoded_body;

	if (mime.empty()) {
		if (scheme == "http" || scheme == "https") {
			return parseGeneratedHtml(body);
		}
		if (scheme == "gopher") {
			mime = "application/x-gopher";
		} else {
			mime = inferMimeFromPath(url);
		}
	}

	if (mime == "text/html" || mime == "application/xhtml+xml") {
		return parseGeneratedHtml(body);
	}
	if (mime == "text/gemini" || mime == "text/x-gemini") {
		return parseGeneratedHtml(renderGemtext(body, scheme == "spartan"));
	}
	if (scheme == "spartan" && mime == "text/plain") {
		if (body.find("=>") != std::string::npos ||
		    body.find("=:") != std::string::npos ||
		    body.find("\n#") != std::string::npos) {
			return parseGeneratedHtml(renderGemtext(body, true));
		}
	}
	if (mime == "application/x-gopher" || scheme == "gopher") {
		std::string type = gopherItemType(url);
		if (type == "h") {
			return parseGeneratedHtml(body);
		}
		if (!type.empty() &&
		    (type == "2" || type == "4" || type == "5" || type == "6" ||
		     type == "8" || type == "9" || type == "I" || type == "g" ||
		     type == "s" || type == "T" || isBinaryMime(mime))) {
			return parseGeneratedHtml(renderBinaryPlaceholder("gopher " + type));
		}
		if (looksLikeGopherMenu(body)) {
			return parseGeneratedHtml(renderGopherMenu(body));
		}
		if (bodyHasNul(body)) {
			return parseGeneratedHtml(renderBinaryPlaceholder("gopher " + type));
		}
		return parseGeneratedHtml(renderPlainText(body));
	}
	if (options.directory_listing && (scheme == "ftp" || scheme == "ftps")) {
		std::string listing = renderFtpListing(body, url);
		if (!listing.empty()) {
			return parseGeneratedHtml(listing);
		}
	}
	if (isBinaryMime(mime) || bodyHasNul(body)) {
		return parseGeneratedHtml(renderBinaryPlaceholder(mime));
	}
	if (mime == "text/plain" || !mime.empty()) {
		return parseGeneratedHtml(renderPlainText(body));
	}
	// Unknown text-like content falls back to plain text.
	if (scheme == "finger" || scheme == "gemini" || scheme == "spartan" ||
	    scheme == "file" || scheme == "smb") {
		return parseGeneratedHtml(renderPlainText(body));
	}
	return parseGeneratedHtml(renderPlainText(body));
}
