use std::path::{Component, Path, PathBuf};

use axum::body::Body;
use axum::http::header::CONTENT_TYPE;
use axum::http::{HeaderValue, Method, Response, StatusCode};

use crate::web::empty_response;

pub(crate) async fn handle_static_request(
    static_root: &Path,
    method: Method,
    path: &str,
) -> Response<Body> {
    if method != Method::GET && method != Method::HEAD {
        return empty_response(StatusCode::METHOD_NOT_ALLOWED, false);
    }

    let resolved = match resolve_static_path(static_root, path) {
        Some(path) => path,
        None => return empty_response(StatusCode::NOT_FOUND, false),
    };

    let metadata = match tokio::fs::metadata(&resolved).await {
        Ok(metadata) if metadata.is_file() => metadata,
        _ => return empty_response(StatusCode::NOT_FOUND, false),
    };

    match tokio::fs::read(&resolved).await {
        Ok(bytes) => {
            let body = if method == Method::HEAD {
                Body::empty()
            } else {
                Body::from(bytes)
            };
            let mut response = Response::new(body);
            *response.status_mut() = StatusCode::OK;
            response.headers_mut().insert(
                CONTENT_TYPE,
                HeaderValue::from_static(content_type_for_path(&resolved)),
            );
            if method == Method::HEAD {
                let len = metadata.len().to_string();
                if let Ok(value) = HeaderValue::from_str(&len) {
                    response
                        .headers_mut()
                        .insert(axum::http::header::CONTENT_LENGTH, value);
                }
            }
            response
        }
        Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, false),
    }
}

pub(crate) fn resolve_static_path(root: &Path, request_path: &str) -> Option<PathBuf> {
    if request_path == "/" {
        return Some(root.join("index.html"));
    }
    if !request_path.starts_with('/') || request_path.ends_with('/') || request_path.contains('\\')
    {
        return None;
    }

    let mut resolved = root.to_path_buf();
    for component in Path::new(&request_path[1..]).components() {
        match component {
            Component::Normal(part) => resolved.push(part),
            _ => return None,
        }
    }
    Some(resolved)
}

fn content_type_for_path(path: &Path) -> &'static str {
    match path.extension().and_then(|ext| ext.to_str()) {
        Some("html") => "text/html; charset=utf-8",
        Some("js") => "application/javascript",
        Some("css") => "text/css; charset=utf-8",
        Some("json") => "application/json",
        Some("svg") => "image/svg+xml",
        Some("png") => "image/png",
        Some("ico") => "image/x-icon",
        _ => "application/octet-stream",
    }
}

#[cfg(test)]
mod tests {
    use std::path::Path;

    use crate::ipc::test_support::test_guard;
    use crate::static_files::resolve_static_path;

    #[test]
    fn rejects_invalid_static_paths() {
        let _guard = test_guard();
        let root = Path::new("/tmp/webapp");
        assert!(resolve_static_path(root, "/foo/../bar").is_none());
        assert!(resolve_static_path(root, "/foo/").is_none());
        assert!(resolve_static_path(root, "/foo\\bar").is_none());
    }
}
