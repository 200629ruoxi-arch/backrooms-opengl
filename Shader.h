#ifndef SHADER_H
#define SHADER_H

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

// =============================================================================
//  Shader：从磁盘读取 .vert/.frag 并编译链接
//  硬性要求：GLSL 必须是独立文件、运行时读取，不能内联字符串
//  另外做了"逐级向上找文件"的兜底，工作目录被设成 x64\Debug 也能找到 shader
// =============================================================================
class Shader
{
public:
    unsigned int ID = 0;

    Shader(const char* vertexPath, const char* fragmentPath)
    {
        std::string vertexCode = readFile(vertexPath);
        std::string fragmentCode = readFile(fragmentPath);

        const char* vCode = vertexCode.c_str();
        const char* fCode = fragmentCode.c_str();

        unsigned int vertex = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(vertex, 1, &vCode, NULL);
        glCompileShader(vertex);
        checkCompileErrors(vertex, "VERTEX " + std::string(vertexPath));

        unsigned int fragment = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(fragment, 1, &fCode, NULL);
        glCompileShader(fragment);
        checkCompileErrors(fragment, "FRAGMENT " + std::string(fragmentPath));

        ID = glCreateProgram();
        glAttachShader(ID, vertex);
        glAttachShader(ID, fragment);
        glLinkProgram(ID);
        checkCompileErrors(ID, "PROGRAM");

        glDeleteShader(vertex);
        glDeleteShader(fragment);
    }

    void use() const { glUseProgram(ID); }

    void setInt(const std::string& name, int value) const
    {
        glUniform1i(glGetUniformLocation(ID, name.c_str()), value);
    }
    void setFloat(const std::string& name, float value) const
    {
        glUniform1f(glGetUniformLocation(ID, name.c_str()), value);
    }
    void setVec2(const std::string& name, const glm::vec2& value) const
    {
        glUniform2fv(glGetUniformLocation(ID, name.c_str()), 1, &value[0]);
    }
    void setVec3(const std::string& name, const glm::vec3& value) const
    {
        glUniform3fv(glGetUniformLocation(ID, name.c_str()), 1, &value[0]);
    }
    void setMat4(const std::string& name, const glm::mat4& mat) const
    {
        glUniformMatrix4fv(glGetUniformLocation(ID, name.c_str()), 1, GL_FALSE, &mat[0][0]);
    }

    // 数组 uniform：一次提交整组 vec3（光源数组用这个）
    // GLSL 里数组 uniform 的合法查询名是 "xxx[0]"，这里自动补上
    void setVec3Array(const std::string& name, const std::vector<glm::vec3>& arr) const
    {
        if (arr.empty()) return;
        std::string full = name;
        if (full.back() != ']') full += "[0]";
        glUniform3fv(glGetUniformLocation(ID, full.c_str()), (GLsizei)arr.size(), &arr[0][0]);
    }

private:
    static std::string readFile(const char* path)
    {
        const char* prefixes[] = { "", "../", "../../", "../../../" };
        for (const char* p : prefixes)
        {
            std::ifstream f(std::string(p) + path, std::ios::in | std::ios::binary);
            if (!f.is_open()) continue;
            std::stringstream ss;
            ss << f.rdbuf();
            return ss.str();
        }
        std::cout << "[Shader] cannot open: " << path << " (searched upward)" << std::endl;
        return std::string();
    }

    void checkCompileErrors(unsigned int shader, std::string type) const
    {
        int success = 0;
        char infoLog[2048];

        if (type.find("PROGRAM") == std::string::npos)
        {
            glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
            if (!success)
            {
                glGetShaderInfoLog(shader, 2048, NULL, infoLog);
                std::cout << "[Shader] compile failed (" << type << ")\n" << infoLog << std::endl;
            }
        }
        else
        {
            glGetProgramiv(shader, GL_LINK_STATUS, &success);
            if (!success)
            {
                glGetProgramInfoLog(shader, 2048, NULL, infoLog);
                std::cout << "[Shader] link failed\n" << infoLog << std::endl;
            }
        }
    }
};

#endif
