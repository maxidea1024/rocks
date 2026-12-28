// 레벨 스크립트 요청이 가리키는 파일과 프로젝트 폴더다(Docs/Design/SparksLevelScriptCommands.ko.md 4절). 주소는 웹 페이지도 만들 수
// 있으므로 글자를 먼저 보고, 디스크는 그 뒤에 본다. `vscode`를 쓰지 않아 node로 시험한다.

import * as fs from "fs/promises";
import * as path from "path";
import { fileURLToPath } from "url";

export const SourceExtension = ".spark";
const PackageFileName = "SparksPackage.json5";
const NetworkPrefix = "\\\\";
const DevicePrefix = NetworkPrefix + ".";

export interface LevelScriptTarget {
    readonly file: string;
    readonly folder: string;
    // 네트워크 경로의 서버 이름이다. 디스크를 보기 전에 사용자에게 묻는다(보는 것만으로 로그인 정보가 그 서버로 간다).
    readonly servers: readonly string[];
}

// 요청의 `uri`와 `folder`를 푼다. 디스크는 보지 않는다. 쓸 수 없으면 까닭을 던진다.
export function readTarget(uri: unknown, folder: unknown): LevelScriptTarget {
    const target = { file: readPath(uri, "uri"), folder: readPath(folder, "folder") };
    if (!target.file.endsWith(SourceExtension)) {
        throw new Error("The request does not name a '.spark' file.");
    }

    if (!isInside(target.folder, target.file)) {
        throw new Error("The file of the request is not in its folder.");
    }

    const servers = [target.folder, target.file].map(serverOf).filter((server) => server !== undefined);
    return { ...target, servers: [...new Set(servers)] };
}

// 폴더와 파일이 있고, 파일이 그 폴더 안의 Sparks 패키지에 있는지다. 디스크를 본다. 볼 수 없으면(권한, 허용하지 않은 네트워크 서버)
// 까닭을 던진다.
export async function isSparksSource(target: LevelScriptTarget): Promise<boolean> {
    if (!(await exists(target.folder, "folder")) || !(await exists(target.file, "file"))) {
        return false;
    }

    for (let directory = path.dirname(target.file); ; directory = path.dirname(directory)) {
        if (await exists(path.join(directory, PackageFileName), "file")) {
            return true;
        }

        if (isSamePath(directory, target.folder) || directory === path.dirname(directory)) {
            return false;
        }
    }
}

// Windows에서는 대소문자를 무시한다.
export function isSamePath(left: string, right: string): boolean {
    return path.relative(left, right) === "";
}

function isInside(folder: string, file: string): boolean {
    const relative = path.relative(folder, file);
    return relative !== "" && relative.split(path.sep)[0] !== ".." && !path.isAbsolute(relative);
}

function readPath(value: unknown, key: string): string {
    if (typeof value !== "string") {
        throw new Error(`The request has no '${key}'.`);
    }

    let file: string;
    try {
        // `file:`이 아니거나, 절대 경로가 아니거나, 구분자를 encoding한 값은 던진다.
        file = fileURLToPath(value);
    } catch {
        throw new Error(`The '${key}' of the request is not a file URI.`);
    }

    // `\\.\`은 파일이 아니라 장치다.
    if (file.includes("\0") || file.startsWith(DevicePrefix)) {
        throw new Error(`The '${key}' of the request is not a file URI.`);
    }

    return path.resolve(file);
}

function serverOf(file: string): string | undefined {
    return file.startsWith(NetworkPrefix) ? file.slice(NetworkPrefix.length).split(path.sep)[0] : undefined;
}

async function exists(file: string, kind: "file" | "folder"): Promise<boolean> {
    try {
        const found = await fs.stat(file);
        return kind === "file" ? found.isFile() : found.isDirectory();
    } catch (error) {
        const code = (error as NodeJS.ErrnoException).code;
        if (code === "ENOENT" || code === "ENOTDIR") {
            return false;
        }

        // VS Code는 확장이 설정에 없는 네트워크 서버를 읽지 못하게 한다.
        if (code === "ERR_UNC_HOST_NOT_ALLOWED") {
            throw new Error(`VS Code does not allow the network server '${serverOf(file)}'. Add it to the 'security.allowedUNCHosts' setting and restart VS Code.`);
        }

        throw error;
    }
}
